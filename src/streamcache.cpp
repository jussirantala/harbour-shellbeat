#include "streamcache.h"

#include "mp4boxes.h"
#include "sshclient.h"
#include "transcode.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QStorageInfo>
#include <QThread>

namespace {
constexpr qint64 firstChunkBytes = 64 * 1024;   // small first read after a start or jump: playback starts sooner
constexpr qint64 chunkBytes = 256 * 1024;
constexpr qint64 minimumFreeBytes = 200LL * 1024 * 1024; // free space that must remain after caching a file

QString jobKey(const StreamCache::Request &r)
{
    return r.source.id + QLatin1Char('\n') + r.path + QLatin1Char('\n') + QString::number(r.kbps) + QLatin1Char('\n')
           + QString::number(r.startSeconds, 'f', 3);
}

// True when there is room for size bytes plus the reserve. The previous track's file may still be on its way out
// (its download thread removes it once it notices the cancel), so a short shortage is given a moment to clear.
bool hasRoomFor(const GrowingFile &out, qint64 size, const QString &directory)
{
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (QStorageInfo(directory).bytesAvailable() >= size + minimumFreeBytes) return true;
        if (out.isCancelled()) return false;
        QThread::msleep(100);
    }
    return false;
}

void downloadFile(StreamJob &job, const StreamCache::Request &request, const QString &directory)
{
    GrowingFile &out = job.file;
    SshClient client;
    QString error;
    if (out.isCancelled()) return;
    if (client.open(SourceStore::targetFor(request.source), SourceStore::trustedFingerprint(request.source.host, request.source.port), &error) != SshClient::Ok) {
        out.fail(GrowingFile::ConnectFailure);
        return;
    }
    if (out.isCancelled()) return;
    if (!client.openSftp(&error)) { out.fail(GrowingFile::ConnectFailure); return; }
    if (out.isCancelled()) return;
    SshClient::File file;
    if (!client.openFile(request.path, &file, &error)) { out.fail(GrowingFile::NotFound); return; }
    if (out.isCancelled()) return;
    if (isMp4AudioFile(QFileInfo(request.path).suffix().toLower())) {
        RemoteFileDevice device(&file);
        if (!hasMp4Initialization(device)) { out.fail(GrowingFile::Unsupported); return; }
        if (out.isCancelled()) return;
    }
    const qint64 size = file.size();
    if (size > StreamCache::capBytes || !hasRoomFor(out, size, directory)) {
        out.fail(GrowingFile::TooLarge); // the caller streams this one directly
        return;
    }
    fillFromReader(out, size, [&](qint64 at, char *buffer, qint64 length) { return file.readAt(at, buffer, length); });
}
}

void fillFromReader(GrowingFile &out, qint64 size, const std::function<qint64(qint64, char *, qint64)> &readAt)
{
    out.setReady(size);
    QByteArray buffer(int(chunkBytes), Qt::Uninitialized);
    qint64 cursor = 0;
    bool afterJump = true;
    while (!out.isCancelled()) {
        const qint64 focus = out.takeFocus();
        if (focus >= 0 && focus != cursor) { cursor = focus; afterJump = true; }
        qint64 gapStart = 0, gapEnd = 0;
        if (!out.firstGap(cursor, &gapStart, &gapEnd) && !out.firstGap(0, &gapStart, &gapEnd)) break; // everything is here
        if (gapStart != cursor) afterJump = true;
        cursor = gapStart;
        const qint64 length = qMin(gapEnd - gapStart, afterJump ? firstChunkBytes : chunkBytes);
        const qint64 got = readAt(cursor, buffer.data(), length);
        if (got <= 0) { out.fail(GrowingFile::TransferFailure); return; }
        if (!out.write(cursor, buffer.constData(), got)) { out.fail(GrowingFile::WriteFailure); return; }
        cursor += got;
        afterJump = false;
    }
}

namespace {
void downloadTranscode(StreamJob &job, const StreamCache::Request &request)
{
    GrowingFile &out = job.file;
    const QByteArray command = ffmpegTranscodeCommand(request.path, request.startSeconds, request.kbps);
    SshClient client;
    QString error;
    if (command.isEmpty() || client.open(SourceStore::targetFor(request.source), SourceStore::trustedFingerprint(request.source.host, request.source.port), &error) != SshClient::Ok) {
        out.fail(GrowingFile::ConnectFailure);
        return;
    }
    if (out.isCancelled()) return;
    qint64 written = 0;
    bool failedWrite = false;
    std::atomic_bool stop{false}; // ends the command as soon as its output is no longer wanted
    const auto onOutput = [&](const QByteArray &data) {
        if (failedWrite || out.isCancelled()) { stop = true; return; }
        out.setReady(-1); // the first output proves the command works; a no-op afterwards
        if (!out.write(written, data.constData(), data.size())) { failedWrite = true; stop = true; return; }
        written += data.size();
    };
    int status = -1;
    const bool ran = client.exec(command, QByteArray(), onOutput, &status, &error, out.cancelFlag(), &stop);
    if (out.isCancelled()) return;
    if (failedWrite) out.fail(GrowingFile::WriteFailure);
    else if (!ran || status != 0 || written == 0) out.fail(GrowingFile::TransferFailure);
    else out.finish();
}

class JobThread : public QThread
{
public:
    JobThread(const std::shared_ptr<StreamJob> &job, const StreamCache::Request &request, const QString &directory)
        : m_job(job), m_request(request), m_directory(directory) {}

protected:
    void run() override
    {
        if (m_request.kbps > 0) downloadTranscode(*m_job, m_request);
        else downloadFile(*m_job, m_request, m_directory);
        m_job.reset();
    }

private:
    std::shared_ptr<StreamJob> m_job;
    StreamCache::Request m_request;
    QString m_directory;
};
}

StreamCache::StreamCache() {}

StreamCache::~StreamCache()
{
    shutdown();
    waitForJobs(5000);
}

bool StreamCache::waitForJobs(int timeoutMs)
{
    QList<QThread *> threads;
    {
        QMutexLocker lock(&m_mutex);
        threads = m_threads;
    }
    QElapsedTimer clock;
    clock.start();
    for (QThread *thread : threads) thread->wait(int(qMax<qint64>(0, timeoutMs - clock.elapsed())));
    QMutexLocker lock(&m_mutex);
    for (int i = m_threads.size() - 1; i >= 0; --i) {
        if (!m_threads.at(i)->isFinished()) continue;
        delete m_threads.takeAt(i);
    }
    if (m_threads.isEmpty()) return true;
    // A thread is stuck inside the SSH library. Killing it there is unsafe, so it is left to die with the process.
    qWarning("Stream cache: %d download thread(s) did not stop in time", int(m_threads.size()));
    return false;
}

bool StreamCache::canReuse(GrowingFile::State state, GrowingFile::Failure failure)
{
    // A too-large file stays marked so every seek goes straight to direct streaming without another SSH session.
    return state == GrowingFile::Opening || state == GrowingFile::Ready || (state == GrowingFile::Failed && failure == GrowingFile::TooLarge);
}

bool StreamCache::setDirectory(const QString &directory)
{
    if (!QDir().mkpath(directory)) return false;
    clearCacheDirectory(directory);
    QMutexLocker lock(&m_mutex);
    m_directory = directory;
    return true;
}

void StreamCache::reapFinished()
{
    for (int i = m_threads.size() - 1; i >= 0; --i) {
        if (!m_threads.at(i)->isFinished()) continue;
        m_threads.at(i)->wait();
        delete m_threads.takeAt(i);
    }
}

std::shared_ptr<StreamJob> StreamCache::acquire(const Request &request)
{
    QMutexLocker lock(&m_mutex);
    if (m_directory.isEmpty()) return nullptr;
    reapFinished();
    const QString key = jobKey(request);
    if (m_active && m_active->key == key) {
        if (canReuse(m_active->file.snapshot().state, m_active->file.failure())) {
            if (request.bytesPerSecond > 0) m_active->bytesPerSecond = request.bytesPerSecond;
            return m_active;
        }
    }
    if (m_active) m_active->file.cancel();
    m_active.reset();
    auto job = std::make_shared<StreamJob>();
    job->key = key;
    job->bytesPerSecond = request.bytesPerSecond;
    const QString name = QStringLiteral("track-%1.part").arg(++m_counter);
    if (!job->file.create(QDir(m_directory).filePath(name))) return nullptr;
    enforceCacheCap(m_directory, capBytes, name);
    m_active = job;
    auto *thread = new JobThread(job, request, m_directory);
    m_threads.append(thread);
    thread->start();
    return job;
}

void StreamCache::shutdown()
{
    QMutexLocker lock(&m_mutex);
    if (m_active) m_active->file.cancel();
    m_active.reset();
}

StreamCache::BufferState StreamCache::bufferState() const
{
    std::shared_ptr<StreamJob> job;
    {
        QMutexLocker lock(&m_mutex);
        job = m_active;
    }
    BufferState state;
    if (!job) return state;
    const GrowingFile::Snapshot s = job->file.snapshot();
    if (s.state != GrowingFile::Opening && s.state != GrowingFile::Ready) return state;
    state.active = true;
    state.complete = s.complete;
    state.waitingMs = s.waitingMs;
    state.ahead = s.ahead;
    state.reserve = job->bytesPerSecond * reserveSeconds;
    if (s.size >= 0) state.reserve = qMin(state.reserve, qMax<qint64>(0, s.size - s.readPosition));
    return state;
}
