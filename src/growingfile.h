#pragma once

#include <QElapsedTimer>
#include <QMap>
#include <QMutex>
#include <QString>
#include <QWaitCondition>
#include <atomic>
#include <functional>

// Set of byte ranges [start, end) that have been received. Adjacent and overlapping ranges are merged.
class RangeSet
{
public:
    void add(qint64 start, qint64 end);
    bool contains(qint64 start, qint64 end) const;
    // Number of consecutive bytes present from offset on (0 when the byte at offset is missing).
    qint64 contiguousFrom(qint64 offset) const;
    // First missing byte at or after offset and below limit; the missing run ends at gapEnd (the next present byte or limit).
    // Returns false when everything in [offset, limit) is present.
    bool firstGap(qint64 offset, qint64 limit, qint64 *gapStart, qint64 *gapEnd) const;
    qint64 total() const;

private:
    QMap<qint64, qint64> m_ranges; // start -> end
};

// A file on disk that is written by one producer thread (a download) while consumers read it: a reader blocks
// until the bytes it needs have arrived. The size may be unknown until the producer calls finish().
// Thread-safe. The mutex only guards the bookkeeping; disk I/O runs outside it, and no caller holds it across network I/O.
class GrowingFile
{
public:
    enum State { Opening, Ready, Failed, Cancelled };
    // Why a producer failed; the HTTP layer maps it to a status code.
    enum Failure { NoFailure, ConnectFailure, NotFound, Unsupported, TooLarge, WriteFailure, TransferFailure };
    using Interrupted = std::function<bool()>;

    GrowingFile();
    ~GrowingFile(); // closes and removes the file
    GrowingFile(const GrowingFile &) = delete;
    GrowingFile &operator=(const GrowingFile &) = delete;
    bool create(const QString &path);
    QString path() const { return m_path; }

    // ---- producer side
    void setReady(qint64 size); // size -1: unknown until finish()
    void fail(Failure failure);
    void cancel();
    bool write(qint64 offset, const char *data, qint64 length); // false if the disk write failed
    void finish(); // unknown size: the data written so far is the whole file
    // A reader waiting for an offset asks the producer to continue there; returns -1 when nobody asked.
    qint64 takeFocus();
    bool firstGap(qint64 from, qint64 *gapStart, qint64 *gapEnd) const;
    const std::atomic_bool *cancelFlag() const { return &m_cancelled; }
    bool isCancelled() const { return m_cancelled.load(); }

    // ---- consumer side
    // Waits until the producer is ready or has failed; interrupted() is polled while waiting.
    State waitReady(const Interrupted &interrupted);
    Failure failure() const;
    qint64 size() const; // -1 while unknown
    bool isComplete() const;
    // Reads up to length bytes at offset, waiting until at least one byte is there. Returns the bytes read, 0 at the
    // end of the file, -1 on failure, cancel or interruption. Bytes that arrived before a failure can still be read.
    qint64 read(qint64 offset, char *buffer, qint64 length, const Interrupted &interrupted);

    struct Snapshot {
        State state = Opening;
        bool complete = false;
        qint64 size = -1;
        qint64 readPosition = 0;   // end of the last read
        qint64 ahead = 0;          // consecutive bytes available from readPosition
        qint64 waitingMs = 0;      // how long a reader has been blocked, 0 if none is
    };
    Snapshot snapshot() const;

private:
    qint64 contiguousLocked(qint64 offset) const;
    mutable QMutex m_mutex;
    QWaitCondition m_changed;
    QString m_path;
    int m_fd = -1;
    RangeSet m_have;
    State m_state = Opening;
    Failure m_failure = NoFailure;
    qint64 m_size = -1;
    bool m_complete = false;
    qint64 m_focus = -1;
    qint64 m_readPosition = 0;
    int m_waiters = 0;
    qint64 m_waitStartMs = 0;
    QElapsedTimer m_clock;
    std::atomic_bool m_cancelled{false};
};

// Deletes the oldest regular files in directory (by modification time) until the total size is at most capBytes.
// The file named keepName is never deleted. Returns the number of files removed.
int enforceCacheCap(const QString &directory, qint64 capBytes, const QString &keepName);
// Removes every regular file in directory.
void clearCacheDirectory(const QString &directory);
