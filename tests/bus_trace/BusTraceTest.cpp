/*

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

#include <atomic>
#include <cstring>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QThread>
#include <QtTest>

#include "core/Backend.h"
#include "core/BusMessage.h"
#include "core/BusTrace.h"

namespace
{

constexpr int64_t k_baseUs = 1757000000000000LL;

BusMessage makeFrame(uint64_t seq, int64_t timestampUs)
{
    BusMessage msg(0x201);
    msg.setLength(8);
    msg.setTimestamp_us(timestampUs);
    for (uint8_t b = 0; b < 8; ++b) {
        msg.setByte(b, static_cast<uint8_t>((seq >> (b * 8)) & 0xFFu));
    }
    return msg;
}

uint64_t decodeFrameSeq(const BusMessage &msg)
{
    uint64_t seq = 0;
    for (uint8_t b = 0; b < 8; ++b) {
        seq |= static_cast<uint64_t>(msg.getByte(b)) << (b * 8);
    }
    return seq;
}

void flushNow(BusTrace &trace)
{
    QVERIFY(QMetaObject::invokeMethod(&trace, "flushQueue", Qt::DirectConnection));
}

} // namespace

class BusTraceTest : public QObject
{
    Q_OBJECT

private slots:
    void readSinceIncrementalBatches();
    void readSinceAcrossMultiplePrunesAndDrops();
    void clearIncrementsGenerationAndSetsReset();
    void readRecentWindowBoundaries();
    void concurrentProducerPruneAndReaderStress();
    void concurrentClearAndReaderStress();
};

void BusTraceTest::readSinceIncrementalBatches()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);

    const BusTraceBatch emptyBatch = trace.readSince(0, 0);
    QVERIFY(emptyBatch.messages.isEmpty());
    QCOMPARE(emptyBatch.nextSeq, 0ULL);
    QCOMPARE(emptyBatch.generation, 0ULL);
    QCOMPARE(emptyBatch.droppedCount, 0ULL);
    QVERIFY(!emptyBatch.reset);

    for (uint64_t i = 0; i < 10; ++i) {
        trace.enqueueMessage(makeFrame(i, k_baseUs + static_cast<int64_t>(i * 1000)), true);
    }
    flushNow(trace);

    uint64_t cursor = 0;
    uint64_t gen = 0;
    QVector<uint64_t> received;
    for (;;) {
        const BusTraceBatch batch = trace.readSince(cursor, gen, 4);
        QCOMPARE(batch.generation, 0ULL);
        QCOMPARE(batch.droppedCount, 0ULL);
        QVERIFY(!batch.reset);
        if (batch.messages.isEmpty()) {
            break;
        }
        QVERIFY(batch.messages.size() <= 4);
        for (const BusMessage &msg : batch.messages) {
            received.append(decodeFrameSeq(msg));
        }
        cursor = batch.nextSeq;
    }

    QCOMPARE(received.size(), 10);
    QCOMPARE(cursor, 10ULL);
    for (int i = 0; i < 10; ++i) {
        QCOMPARE(received.at(i), static_cast<uint64_t>(i));
    }

    for (uint64_t i = 10; i < 15; ++i) {
        trace.enqueueMessage(makeFrame(i, k_baseUs + static_cast<int64_t>(i * 1000)), true);
    }
    flushNow(trace);

    const BusTraceBatch tail = trace.readSince(cursor, gen);
    QCOMPARE(tail.messages.size(), 5);
    QCOMPARE(tail.nextSeq, 15ULL);
    QCOMPARE(tail.droppedCount, 0ULL);
    QVERIFY(!tail.reset);
    for (int i = 0; i < 5; ++i) {
        QCOMPARE(decodeFrameSeq(tail.messages.at(i)), static_cast<uint64_t>(10 + i));
    }

    // Beyond endSeq safely clamps to endSeq with no messages.
    const BusTraceBatch clamped = trace.readSince(999, gen);
    QVERIFY(clamped.messages.isEmpty());
    QCOMPARE(clamped.nextSeq, 15ULL);
    QCOMPARE(clamped.droppedCount, 0ULL);
    QVERIFY(!clamped.reset);
}

void BusTraceTest::readSinceAcrossMultiplePrunesAndDrops()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);
    trace.setMaxSize(100);

    uint64_t fastCursor = 0;
    uint64_t slowCursor = 0;
    uint64_t gen = 0;
    uint64_t nextFrame = 0;
    int pruneSignals = 0;
    connect(&trace, &BusTrace::afterRemove, this, [&](int count) {
        if (count > 0) {
            ++pruneSignals;
        }
    });

    // Push 350 frames in chunks of 25 to trigger multiple head prunes.
    QVector<uint64_t> fastSeen;
    for (int round = 0; round < 14; ++round) {
        for (int i = 0; i < 25; ++i) {
            trace.enqueueMessage(makeFrame(nextFrame, k_baseUs + static_cast<int64_t>(nextFrame * 1000)), true);
            ++nextFrame;
        }
        flushNow(trace);

        const BusTraceBatch fastBatch = trace.readSince(fastCursor, gen);
        QCOMPARE(fastBatch.droppedCount, 0ULL);
        QVERIFY(!fastBatch.reset);
        for (const BusMessage &msg : fastBatch.messages) {
            fastSeen.append(decodeFrameSeq(msg));
        }
        fastCursor = fastBatch.nextSeq;
    }

    QVERIFY(pruneSignals >= 3);
    QCOMPARE(fastCursor, 350ULL);
    QCOMPARE(fastSeen.size(), 350);
    for (int i = 0; i < 350; ++i) {
        QCOMPARE(fastSeen.at(i), static_cast<uint64_t>(i));
    }

    // Slow consumer lags at seq=5 after multiple prunes: must explicitly report droppedCount.
    slowCursor = 5;
    const BusTraceBatch lagged = trace.readSince(slowCursor, gen);
    QVERIFY(!lagged.reset);
    QVERIFY(lagged.droppedCount > 0);
    QCOMPARE(lagged.messages.size(), static_cast<int>(trace.size()));
    const uint64_t firstSurviving = decodeFrameSeq(lagged.messages.first());
    QCOMPARE(lagged.droppedCount, firstSurviving - slowCursor);
    QCOMPARE(lagged.nextSeq, 350ULL);
    for (int i = 0; i < lagged.messages.size(); ++i) {
        QCOMPARE(decodeFrameSeq(lagged.messages.at(i)), firstSurviving + static_cast<uint64_t>(i));
    }
}

void BusTraceTest::clearIncrementsGenerationAndSetsReset()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);

    for (uint64_t i = 0; i < 6; ++i) {
        trace.enqueueMessage(makeFrame(i, k_baseUs + static_cast<int64_t>(i * 1000)), true);
    }
    flushNow(trace);

    const BusTraceBatch b0 = trace.readSince(0, 0);
    QCOMPARE(b0.messages.size(), 6);
    QCOMPARE(b0.nextSeq, 6ULL);
    QCOMPARE(b0.generation, 0ULL);
    QVERIFY(!b0.reset);

    trace.clear();

    // Old generation on empty trace after clear -> reset=true, new generation=1, nextSeq=0.
    const BusTraceBatch afterClearEmpty = trace.readSince(b0.nextSeq, b0.generation);
    QVERIFY(afterClearEmpty.reset);
    QCOMPARE(afterClearEmpty.generation, 1ULL);
    QCOMPARE(afterClearEmpty.nextSeq, 0ULL);
    QCOMPARE(afterClearEmpty.droppedCount, 0ULL);
    QVERIFY(afterClearEmpty.messages.isEmpty());

    // Push new frames after clear, consumer still holding generation 0 must see reset=true + new frames.
    for (uint64_t i = 100; i < 105; ++i) {
        trace.enqueueMessage(makeFrame(i, k_baseUs + static_cast<int64_t>(i * 1000)), true);
    }
    flushNow(trace);

    const BusTraceBatch afterClearWithData = trace.readSince(b0.nextSeq, b0.generation, 3);
    QVERIFY(afterClearWithData.reset);
    QCOMPARE(afterClearWithData.generation, 1ULL);
    QCOMPARE(afterClearWithData.droppedCount, 0ULL);
    QCOMPARE(afterClearWithData.messages.size(), 3);
    QCOMPARE(afterClearWithData.nextSeq, 3ULL);
    QCOMPARE(decodeFrameSeq(afterClearWithData.messages.at(0)), 100ULL);
    QCOMPARE(decodeFrameSeq(afterClearWithData.messages.at(2)), 102ULL);

    // Follow-up read using updated cursor and generation resumes seamlessly with reset=false.
    const BusTraceBatch resumed = trace.readSince(afterClearWithData.nextSeq, afterClearWithData.generation);
    QVERIFY(!resumed.reset);
    QCOMPARE(resumed.generation, 1ULL);
    QCOMPARE(resumed.messages.size(), 2);
    QCOMPARE(resumed.nextSeq, 5ULL);
    QCOMPARE(decodeFrameSeq(resumed.messages.at(0)), 103ULL);
    QCOMPARE(decodeFrameSeq(resumed.messages.at(1)), 104ULL);
}

void BusTraceTest::readRecentWindowBoundaries()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);

    // Empty trace
    const BusTraceBatch emptyWin = trace.readRecentWindow(10);
    QVERIFY(emptyWin.messages.isEmpty());
    QCOMPARE(emptyWin.nextSeq, 0ULL);
    QCOMPARE(emptyWin.generation, 0ULL);
    QCOMPARE(emptyWin.droppedCount, 0ULL);
    QVERIFY(!emptyWin.reset);

    // 11 frames at 0s, 1s, ..., 10s
    for (uint64_t s = 0; s <= 10; ++s) {
        trace.enqueueMessage(makeFrame(s, k_baseUs + static_cast<int64_t>(s * 1000000LL)), true);
    }
    flushNow(trace);

    // windowSeconds <= 0 returns all published messages
    const BusTraceBatch allZero = trace.readRecentWindow(0);
    QCOMPARE(allZero.messages.size(), 11);
    QCOMPARE(allZero.nextSeq, 11ULL);
    QCOMPARE(decodeFrameSeq(allZero.messages.first()), 0ULL);
    QCOMPARE(decodeFrameSeq(allZero.messages.last()), 10ULL);

    const BusTraceBatch allNeg = trace.readRecentWindow(-5);
    QCOMPARE(allNeg.messages.size(), 11);
    QCOMPARE(allNeg.nextSeq, 11ULL);

    // Last 3 seconds from t=10s -> cutoff=7s, inclusive [7, 8, 9, 10]
    const BusTraceBatch last3 = trace.readRecentWindow(3);
    QCOMPARE(last3.messages.size(), 4);
    QCOMPARE(last3.nextSeq, 11ULL);
    QCOMPARE(last3.generation, 0ULL);
    QCOMPARE(decodeFrameSeq(last3.messages.first()), 7ULL);
    QCOMPARE(decodeFrameSeq(last3.messages.last()), 10ULL);

    // Window larger than trace span returns all messages
    const BusTraceBatch wide = trace.readRecentWindow(60);
    QCOMPARE(wide.messages.size(), 11);
    QCOMPARE(wide.nextSeq, 11ULL);

    // After prune, readRecentWindow().nextSeq must align with global monotonic sequence for readSince().
    trace.setMaxSize(5);
    trace.enqueueMessage(makeFrame(11, k_baseUs + 11000000LL), true);
    flushNow(trace);
    const BusTraceBatch prunedWin = trace.readRecentWindow(2);
    QCOMPARE(prunedWin.nextSeq, 12ULL);
    QCOMPARE(decodeFrameSeq(prunedWin.messages.first()), 9ULL);
    QCOMPARE(decodeFrameSeq(prunedWin.messages.last()), 11ULL);

    trace.enqueueMessage(makeFrame(12, k_baseUs + 12000000LL), true);
    flushNow(trace);
    const BusTraceBatch follow = trace.readSince(prunedWin.nextSeq, prunedWin.generation);
    QCOMPARE(follow.messages.size(), 1);
    QCOMPARE(decodeFrameSeq(follow.messages.first()), 12ULL);
    QCOMPARE(follow.droppedCount, 0ULL);
}

void BusTraceTest::concurrentProducerPruneAndReaderStress()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);
    trace.setMaxSize(200);

    constexpr uint64_t k_totalFrames = 20000;
    constexpr uint64_t k_batchSize = 50;
    constexpr uint64_t k_maxInFlightBatches = 2;
    std::atomic<uint64_t> producedBatches{0};
    std::atomic<uint64_t> flushedBatches{0};
    std::atomic<bool> producerDone{false};
    std::atomic<bool> stopReader{false};
    std::atomic<int> pruneCount{0};

    connect(&trace, &BusTrace::afterRemove, this, [&](int count) {
        if (count > 0) {
            pruneCount.fetch_add(1, std::memory_order_relaxed);
        }
    });

    QString readerError;
    std::atomic<bool> readerReady{false};
    std::atomic<bool> readerFailed{false};
    std::atomic<uint64_t> totalRead{0};
    std::atomic<uint64_t> totalDropped{0};
    std::atomic<uint64_t> windowChecks{0};

    QThread *reader = QThread::create([&]() {
        auto fail = [&](const QString &msg) {
            readerError = msg;
            readerFailed.store(true, std::memory_order_release);
        };
        uint64_t cursor = 0;
        uint64_t gen = 0;
        int64_t lastTsUs = 0;
        int iter = 0;
        readerReady.store(true, std::memory_order_release);

        while (!stopReader.load(std::memory_order_acquire)) {
            const BusTraceBatch batch = trace.readSince(cursor, gen);
            if (batch.reset || batch.generation != gen) {
                fail(QStringLiteral("Unexpected reset/generation change"));
                return;
            }
            if (batch.droppedCount > 0) {
                totalDropped.fetch_add(batch.droppedCount, std::memory_order_relaxed);
                cursor += batch.droppedCount;
            }
            for (const BusMessage &msg : batch.messages) {
                if (msg.getTimestamp_us() == 0 && msg.getRawId() == 0 && msg.getLength() == 0) {
                    fail(QStringLiteral("Observed default empty BusMessage"));
                    return;
                }
                if (msg.getTimestamp_us() < lastTsUs) {
                    fail(QStringLiteral("Timestamp went backwards"));
                    return;
                }
                const uint64_t seq = decodeFrameSeq(msg);
                if (seq != cursor) {
                    fail(QStringLiteral("Sequence mismatch: expected %1, got %2")
                             .arg(cursor).arg(seq));
                    return;
                }
                lastTsUs = msg.getTimestamp_us();
                ++cursor;
                totalRead.fetch_add(1, std::memory_order_relaxed);
            }
            if (batch.nextSeq != cursor) {
                fail(QStringLiteral("nextSeq mismatch: %1 != %2")
                         .arg(batch.nextSeq).arg(cursor));
                return;
            }

            if ((++iter % 16) == 0) {
                const BusTraceBatch win = trace.readRecentWindow(1);
                int64_t prevWinTs = 0;
                for (const BusMessage &m : win.messages) {
                    if (m.getTimestamp_us() == 0 && m.getRawId() == 0 && m.getLength() == 0) {
                        fail(QStringLiteral("Empty BusMessage in readRecentWindow"));
                        return;
                    }
                    if (m.getTimestamp_us() < prevWinTs) {
                        fail(QStringLiteral("Non-monotonic timestamp in readRecentWindow"));
                        return;
                    }
                    prevWinTs = m.getTimestamp_us();
                }
                windowChecks.fetch_add(1, std::memory_order_relaxed);
            }

            if (batch.messages.isEmpty()) {
                QThread::yieldCurrentThread();
            }
        }
    });

    QThread *producer = QThread::create([&]() {
        uint64_t batchIndex = 0;
        for (uint64_t i = 0; i < k_totalFrames; ++i) {
            const bool isBatchEnd = (((i + 1) % k_batchSize) == 0);
            trace.enqueueMessage(makeFrame(i, k_baseUs + static_cast<int64_t>(i * 250)), !isBatchEnd);
            if (isBatchEnd) {
                ++batchIndex;
                producedBatches.store(batchIndex, std::memory_order_release);
                while (batchIndex - flushedBatches.load(std::memory_order_acquire) >= k_maxInFlightBatches
                       && !readerFailed.load(std::memory_order_acquire)) {
                    QThread::yieldCurrentThread();
                }
            }
        }
        producerDone.store(true, std::memory_order_release);
    });

    reader->start();
    while (!readerReady.load(std::memory_order_acquire)) {
        QThread::yieldCurrentThread();
    }
    producer->start();

    while (!producerDone.load(std::memory_order_acquire)
           || flushedBatches.load(std::memory_order_acquire) < producedBatches.load(std::memory_order_acquire)) {
        const uint64_t targetBatch = producedBatches.load(std::memory_order_acquire);
        if (targetBatch > flushedBatches.load(std::memory_order_relaxed)) {
            QCoreApplication::processEvents();
            flushNow(trace);
            flushedBatches.store(targetBatch, std::memory_order_release);
        } else {
            QThread::yieldCurrentThread();
        }
    }
    producer->wait();
    delete producer;

    QCoreApplication::processEvents();
    flushNow(trace);

    QElapsedTimer drainTimer;
    drainTimer.start();
    while (totalRead.load(std::memory_order_relaxed) + totalDropped.load(std::memory_order_relaxed) < k_totalFrames
           && !readerFailed.load(std::memory_order_acquire)
           && drainTimer.elapsed() < 5000) {
        QThread::msleep(1);
    }

    stopReader.store(true, std::memory_order_release);
    reader->wait();
    delete reader;

    QVERIFY2(!readerFailed.load(std::memory_order_acquire), qPrintable(readerError));
    QCOMPARE(totalRead.load() + totalDropped.load(), k_totalFrames);
    QVERIFY(totalRead.load() > 0);
    QVERIFY(windowChecks.load() > 0);
    QVERIFY(pruneCount.load() > 20);
}

void BusTraceTest::concurrentClearAndReaderStress()
{
    Backend backend;
    BusTrace trace(backend, nullptr, 1);
    trace.setMaxSize(100);

    std::atomic<bool> readerReady{false};
    std::atomic<bool> stopReader{false};
    std::atomic<bool> readerFailed{false};
    std::atomic<uint64_t> resetsObserved{0};
    std::atomic<uint64_t> iterations{0};
    QString readerError;

    QThread *reader = QThread::create([&]() {
        auto fail = [&](const QString &msg) {
            readerError = msg;
            readerFailed.store(true, std::memory_order_release);
        };
        uint64_t cursor = 0;
        uint64_t gen = 0;
        readerReady.store(true, std::memory_order_release);

        while (!stopReader.load(std::memory_order_acquire)) {
            const BusTraceBatch batch = trace.readSince(cursor, gen, 64);
            if (batch.reset) {
                if (batch.generation <= gen) {
                    fail(QStringLiteral("Generation did not advance on reset"));
                    return;
                }
                gen = batch.generation;
                resetsObserved.fetch_add(1, std::memory_order_relaxed);
            } else if (batch.generation != gen) {
                fail(QStringLiteral("Generation changed without reset=true"));
                return;
            }
            for (const BusMessage &msg : batch.messages) {
                if (msg.getTimestamp_us() == 0 && msg.getRawId() == 0 && msg.getLength() == 0) {
                    fail(QStringLiteral("Observed default empty BusMessage during clear stress"));
                    return;
                }
            }
            cursor = batch.nextSeq;
            iterations.fetch_add(1, std::memory_order_release);
            QThread::yieldCurrentThread();
        }
    });

    reader->start();
    while (!readerReady.load(std::memory_order_acquire)) {
        QThread::yieldCurrentThread();
    }

    uint64_t seq = 0;
    for (int cycle = 0; cycle < 40; ++cycle) {
        for (int i = 0; i < 150; ++i) {
            trace.enqueueMessage(makeFrame(seq, k_baseUs + static_cast<int64_t>(seq * 500)), true);
            ++seq;
        }
        flushNow(trace);
        const uint64_t iterBeforeClear = iterations.load(std::memory_order_acquire);
        trace.clear();
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (iterations.load(std::memory_order_acquire) == iterBeforeClear
               && !readerFailed.load(std::memory_order_acquire)
               && waitTimer.elapsed() < 1000) {
            QThread::yieldCurrentThread();
        }
    }

    const uint64_t finalIter = iterations.load(std::memory_order_acquire);
    QElapsedTimer finishTimer;
    finishTimer.start();
    while (iterations.load(std::memory_order_acquire) <= finalIter + 1
           && !readerFailed.load(std::memory_order_acquire)
           && finishTimer.elapsed() < 1000) {
        QThread::yieldCurrentThread();
    }

    stopReader.store(true, std::memory_order_release);
    reader->wait();
    delete reader;

    QVERIFY2(!readerFailed.load(std::memory_order_acquire), qPrintable(readerError));
    QVERIFY(resetsObserved.load() > 0);
}

QTEST_GUILESS_MAIN(BusTraceTest)
#include "BusTraceTest.moc"
