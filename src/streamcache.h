#pragma once

#include "growingfile.h"
#include "sources.h"

#include <QList>
#include <QMutex>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

class QThread;

// One download into the stream cache: the whole SFTP file, or a server-side Opus transcode (Data saver).
struct StreamJob {
    QString key;
    GrowingFile file;
    std::atomic<qint64> bytesPerSecond{0}; // estimated audio data rate, used to size the buffering reserve
};

// Fills out from readAt(offset, buffer, length) (returns the bytes read, <= 0 on failure) until the whole file is there
// or out is cancelled. Starts at 0, follows the readers' focus when they wait beyond the downloaded part, then fills the gaps.
void fillFromReader(GrowingFile &out, qint64 size, const std::function<qint64(qint64, char *, qint64)> &readAt);

// Read-ahead for the playing track. The track is fetched over one SSH/SFTP session as fast as the link allows into a
// private file in the app's cache directory, and the local HTTP server serves the player from that file. Only one job is
// active: requesting another one cancels the previous one and deletes its file. Nothing is written on the server.
class StreamCache
{
public:
    struct Request {
        SftpSource source;
        QString path;
        int kbps = 0;            // > 0: Ogg Opus transcode at this bitrate starting at startSeconds
        double startSeconds = 0;
        qint64 bytesPerSecond = 0;
    };
    static constexpr qint64 capBytes = 500LL * 1024 * 1024;
    // Seconds of audio that must be buffered before a stalled player resumes.
    static constexpr int reserveSeconds = 10;

    StreamCache();
    ~StreamCache();
    // Creates the directory and removes files left over from an earlier run. Returns false if it cannot be used.
    bool setDirectory(const QString &directory);
    // Returns the job for the request, starting it if needed; null if the cache is unusable.
    std::shared_ptr<StreamJob> acquire(const Request &request);
    void shutdown(); // cancels the active job
    // Waits up to timeoutMs for the download threads to end and frees the finished ones. Threads that are stuck in the
    // SSH library are left running (never terminated); returns false then.
    bool waitForJobs(int timeoutMs);
    // Whether a job in this state is handed out again for the same request instead of starting a new one.
    static bool canReuse(GrowingFile::State state, GrowingFile::Failure failure);

    struct BufferState {
        bool active = false;
        bool complete = false;
        qint64 waitingMs = 0; // a reader is blocked for this long
        qint64 ahead = 0;     // bytes buffered after the read position
        qint64 reserve = 0;   // bytes of the reserve that resumes playback
    };
    BufferState bufferState() const;

private:
    void reapFinished();
    mutable QMutex m_mutex;
    QString m_directory;
    std::shared_ptr<StreamJob> m_active;
    QList<QThread *> m_threads;
    int m_counter = 0;
};
