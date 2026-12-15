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

#pragma once

#include <cstdint>
#include <QObject>
#include <QMutex>

#include "core/TraceFileFormat.h"
#include <QTimer>
#include <QVector>
#include <QMap>
#include <QFile>

#include "BusMessage.h"

class BusInterface;
class CanDbMessage;
class CanDbSignal;
class MeasurementSetup;
class Backend;

struct BusTraceBatch
{
    QVector<BusMessage> messages;
    uint64_t nextSeq = 0;       // Cursor for the next readSince() call (last frame seq + 1)
    uint64_t generation = 0;    // Trace generation at the time of read
    uint64_t droppedCount = 0;  // Explicit gap count when sinceSeq < _baseSeq
    bool reset = false;         // Explicit flag when sinceGeneration != _generation
};

class BusTrace : public QObject
{
    Q_OBJECT

public:
    explicit BusTrace(Backend &backend, QObject *parent, int flushInterval);

    unsigned long size();
    void clear();
    BusMessage getMessage(int idx);
    QVector<BusMessage> getSnapshot(int maxCount = 0);
    [[nodiscard]] BusTraceBatch readSince(uint64_t sinceSeq, uint64_t sinceGeneration, int maxCount = 0);
    [[nodiscard]] BusTraceBatch readRecentWindow(int windowSeconds);
    void enqueueMessage(const BusMessage &msg, bool more_to_follow=false);
    void loadMessages(const QVector<BusMessage> &msgs, bool clearFirst = true);
    void setMaxSize(int maxSize);
    int maxSize() const;
    bool hasPruned() const;

    // Writes the whole trace in `format`; see core/TraceFileWriter.
    void save(QFile &file, TraceFileFormat format);

    bool getMuxedSignalFromCache(const CanDbSignal *signal, uint64_t *raw_value);

signals:
    void afterAppend();
    void beforeRemove(int count);
    void afterRemove(int count);
    void beforeClear();
    void afterClear();

private slots:
    void flushQueue();

private:
    enum {
        pool_chunk_size = 1024
    };

    Backend &_backend;

    QVector<BusMessage> _data;
    int _dataRowsUsed;
    int _newRows;
    uint64_t _baseSeq = 0;
    uint64_t _generation = 0;
    int _maxSize;
    bool _isTimerRunning;
    bool _pruneWarned = false;

    QMap<const CanDbSignal*,uint64_t> _muxCache;

    QRecursiveMutex _mutex;
    QMutex _timerMutex;
    QTimer _flushTimer;

    void startTimer();


};
