/*

  Copyright (c) 2015, 2016 Hubert Denkmair <hubert@denkmair.de>
  Copyright (c) 2026 Schildkroet

  This file is part of cangaroo.

  cangaroo is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 2 of the License, or
  (at your option) any later version.

  cangaroo is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with cangaroo.  If not, see <http://www.gnu.org/licenses/>.

*/

#include "BusTrace.h"
#include <algorithm>
#include <limits>
#include <QMutexLocker>
#include <QFile>

#include "core/Backend.h"
#include "core/BusMessage.h"
#include "core/Log.h"
#include "core/TraceFileWriter.h"
#include "core/TraceRecorder.h"
#include "core/TriggerCaptureManager.h"
#include "core/MotorManager.h"
#include "db/model/CanDbMessage.h"
#include "db/model/CanDbSignal.h"


BusTrace::BusTrace(Backend &backend, QObject *parent, int flushInterval)
  : QObject(parent),
    _backend(backend),
    _dataRowsUsed(0),
    _newRows(0),
    _maxSize(50000),
    _isTimerRunning(false),
    _mutex(),
    _timerMutex(),
    _flushTimer(this)
{
    _data.resize(pool_chunk_size);
    _flushTimer.setSingleShot(true);
    _flushTimer.setInterval(flushInterval);
    connect(&_flushTimer, &QTimer::timeout, this, &BusTrace::flushQueue);
}

unsigned long BusTrace::size()
{
    QMutexLocker locker(&_mutex);
    return _dataRowsUsed;
}

void BusTrace::clear()
{
    QMutexLocker locker(&_mutex);
    emit beforeClear();
    _data.resize(pool_chunk_size);
    _dataRowsUsed = 0;
    _newRows = 0;
    _baseSeq = 0;
    ++_generation;
    _pruneWarned = false;
    _muxCache.clear();
    emit afterClear();
}

BusMessage BusTrace::getMessage(int idx)
{
    QMutexLocker locker(&_mutex);
    if (idx >= (_dataRowsUsed + _newRows)) {
        return BusMessage();
    } else {
        return _data[idx];
    }
}

QVector<BusMessage> BusTrace::getSnapshot(int maxCount)
{
    QMutexLocker locker(&_mutex);
    const int total = _dataRowsUsed + _newRows;
    const int start = (maxCount > 0 && maxCount < total) ? total - maxCount : 0;
    QVector<BusMessage> result;
    result.reserve(total - start);
    for (int i = start; i < total; i++)
    {
        result.append(_data.at(i));
    }
    return result;
}

BusTraceBatch BusTrace::readSince(uint64_t sinceSeq, uint64_t sinceGeneration, int maxCount)
{
    QMutexLocker locker(&_mutex);
    BusTraceBatch batch;
    batch.generation = _generation;

    const uint64_t endSeq = _baseSeq + static_cast<uint64_t>(_dataRowsUsed);
    uint64_t startSeq = _baseSeq;

    if (sinceGeneration != _generation) {
        batch.reset = true;
        startSeq = _baseSeq;
    } else if (sinceSeq < _baseSeq) {
        batch.droppedCount = _baseSeq - sinceSeq;
        startSeq = _baseSeq;
    } else if (sinceSeq >= endSeq) {
        batch.nextSeq = endSeq;
        return batch;
    } else {
        startSeq = sinceSeq;
    }

    uint64_t count = endSeq - startSeq;
    if (maxCount > 0) {
        count = std::min(count, static_cast<uint64_t>(maxCount));
    }

    const int startIdx = static_cast<int>(startSeq - _baseSeq);
    const int copyCount = static_cast<int>(count);
    batch.messages.reserve(copyCount);
    for (int i = 0; i < copyCount; ++i) {
        batch.messages.append(_data.at(startIdx + i));
    }
    batch.nextSeq = startSeq + count;
    return batch;
}

BusTraceBatch BusTrace::readRecentWindow(int windowSeconds)
{
    QMutexLocker locker(&_mutex);
    BusTraceBatch batch;
    batch.generation = _generation;
    batch.nextSeq = _baseSeq + static_cast<uint64_t>(_dataRowsUsed);

    if (_dataRowsUsed <= 0) {
        return batch;
    }

    int startIdx = 0;
    if (windowSeconds > 0) {
        const int64_t latestUs = _data.at(_dataRowsUsed - 1).getTimestamp_us();
        const int64_t windowUs = static_cast<int64_t>(windowSeconds) * 1000000LL;
        const int64_t cutoffUs =
            (latestUs > std::numeric_limits<int64_t>::min() + windowUs)
                ? (latestUs - windowUs)
                : std::numeric_limits<int64_t>::min();

        int lo = 0;
        int hi = _dataRowsUsed - 1;
        while (lo < hi) {
            const int mid = lo + (hi - lo) / 2;
            if (_data.at(mid).getTimestamp_us() < cutoffUs) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        startIdx = lo;
    }

    const int copyCount = _dataRowsUsed - startIdx;
    batch.messages.reserve(copyCount);
    for (int i = startIdx; i < _dataRowsUsed; ++i) {
        batch.messages.append(_data.at(i));
    }
    return batch;
}

void BusTrace::enqueueMessage(const BusMessage &msg, bool more_to_follow)
{
    // Outside _mutex: the recorder and trigger capture manager have their own
    // locks and must see every frame, including ones later pruned from memory.
    if (auto *recorder = _backend.getTraceRecorder())
    {
        recorder->enqueue(msg);
    }
    if (auto *trigger = _backend.getTriggerCaptureManager())
    {
        trigger->enqueue(msg);
    }
    if (auto *motors = _backend.getMotorManager())
    {
        motors->enqueue(msg);
    }

    QMutexLocker locker(&_mutex);

    int idx = _dataRowsUsed + _newRows;
    if (idx>=_data.size()) {
        _data.resize(_data.size() + pool_chunk_size);
    }

    _data[idx] = msg;
    _newRows++;

    if (!more_to_follow) {
        startTimer();
    }
}

void BusTrace::flushQueue()
{
    {
        QMutexLocker locker(&_timerMutex);
        _isTimerRunning = false;
    }

    int toRemove = 0;
    int maxSize = 0;
    uint64_t pruneGeneration = 0;
    bool warnPrune = false;
    {
        QMutexLocker locker(&_mutex);
        if (!_newRows) {
            return;
        }

        // see if we have muxed messages. cache muxed values, if any.
        MeasurementSetup &setup = _backend.getSetup();
        for (int i=_dataRowsUsed; i<_dataRowsUsed + _newRows; i++) {
            BusMessage &msg = _data[i];
            CanDbMessage *dbmsg = setup.findDbMessage(msg);
            if (dbmsg && dbmsg->getMuxer()) {
                for (auto *signal : dbmsg->getSignals()) {
                    if (signal->isMuxed() && signal->isPresentInMessage(msg)) {
                        _muxCache[signal] = signal->extractRawDataFromMessage(msg);
                    }
                }
            }
        }

        _dataRowsUsed += _newRows;
        _newRows = 0;

        // Hard limit check - prune back below maxSize, with 10% headroom so we
        // don't prune on every flush. Covers a limit lowered below the current size.
        if (_dataRowsUsed > _maxSize) {
            toRemove = _dataRowsUsed - _maxSize + _maxSize / 10;
            if (toRemove > _dataRowsUsed) {
                toRemove = _dataRowsUsed;
            }
            maxSize = _maxSize;
            pruneGeneration = _generation;
            warnPrune = !_pruneWarned;
            _pruneWarned = true;
        }
    }

    // Warn once per trace, not on every prune, to keep the log readable.
    if (warnPrune) {
        log_warning(tr("Trace exceeded %1 messages; oldest messages are being discarded "
                       "and will be missing from saved traces. Increase the limit in Settings.")
                        .arg(maxSize));
    }

    // Signals are emitted without holding _mutex so connected models can
    // safely call back into size()/getMessage() while updating their views
    emit afterAppend();

    if (toRemove > 0) {
        emit beforeRemove(toRemove);
        bool removed = false;
        {
            QMutexLocker locker(&_mutex);
            if (_generation == pruneGeneration && toRemove <= _dataRowsUsed) {
                _data.remove(0, toRemove);
                _dataRowsUsed -= toRemove;
                _baseSeq += static_cast<uint64_t>(toRemove);
                removed = true;
            }
        }
        if (removed) {
            emit afterRemove(toRemove);
        }
    }
}

void BusTrace::loadMessages(const QVector<BusMessage> &msgs, bool clearFirst)
{
    if (clearFirst) {
        clear();
    }
    if (msgs.isEmpty()) {
        return;
    }

    {
        QMutexLocker locker(&_mutex);
        const int available = qMax(0, _maxSize - (_dataRowsUsed + _newRows));
        const int toLoad = qMin(static_cast<int>(msgs.size()), available);
        if (toLoad <= 0) {
            _pruneWarned = true;
            return;
        }
        if (toLoad < msgs.size()) {
            _pruneWarned = true;
        }

        const int startIdx = _dataRowsUsed + _newRows;
        const int needed = startIdx + toLoad;
        if (needed > _data.size()) {
            const int chunks = (needed + pool_chunk_size - 1) / pool_chunk_size;
            _data.resize(chunks * pool_chunk_size);
        }

        MeasurementSetup &setup = _backend.getSetup();
        for (int i = 0; i < toLoad; ++i) {
            const BusMessage &msg = msgs.at(i);
            _data[startIdx + i] = msg;
            CanDbMessage *dbmsg = setup.findDbMessage(msg);
            if (dbmsg && dbmsg->getMuxer()) {
                for (auto *signal : dbmsg->getSignals()) {
                    if (signal->isMuxed() && signal->isPresentInMessage(msg)) {
                        _muxCache[signal] = signal->extractRawDataFromMessage(msg);
                    }
                }
            }
        }
        _dataRowsUsed += _newRows + toLoad;
        _newRows = 0;
    }

    emit afterAppend();
}

void BusTrace::setMaxSize(int maxSize)
{
    QMutexLocker locker(&_mutex);
    _maxSize = maxSize;
}

int BusTrace::maxSize() const
{
    return _maxSize;
}

bool BusTrace::hasPruned() const
{
    return _pruneWarned;
}

void BusTrace::startTimer()
{
    QMutexLocker locker(&_timerMutex);
    if (!_isTimerRunning) {
        _isTimerRunning = true;
        QMetaObject::invokeMethod(&_flushTimer, "start", Qt::QueuedConnection);
    }
}

void BusTrace::save(QFile &file, TraceFileFormat format)
{
    QMutexLocker locker(&_mutex);
    const std::span<const BusMessage> messages(_data.constData(), static_cast<std::size_t>(_dataRowsUsed));
    TraceFileWriter::write(file, format, messages,
                           [this](BusInterfaceId id) { return _backend.getInterfaceName(id); });
}

bool BusTrace::getMuxedSignalFromCache(const CanDbSignal *signal, uint64_t *raw_value)
{
    auto it = _muxCache.constFind(signal);
    if (it != _muxCache.constEnd()) {
        *raw_value = it.value();
        return true;
    }
    return false;
}
