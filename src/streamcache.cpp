#include "streamcache.h"

#include "mp4boxes.h"
#include "sshclient.h"
#include "transcode.h"

#include <QDir>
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

void downloadFile(StreamJob &job, const StreamCache::Request &request, const QString &directory)
{
    GrowingFile &out = job.file;
    SshClient client;
    QString error;
    if (client.open(SourceStore::targetFor(request.source), SourceStore::trustedFingerprint(request.source.host, request.source.port), &error) != SshClient::Ok
        || !client.openSftp(&error)) {
        out.fail(GrowingFile::ConnectFailure);
        return;
    }
    SshClient::File file;
    if (!client.openFile(request.path, &file, &error)) { out.fail(GrowingFile::NotFound); return; }
    if (isMp4AudioFile(QFileInfo(request.path).suffix().toLower())) {
        RemoteFileDevice device(&file);
        if (!hasMp4Initialization(device)) { out.fail(GrowingFile::Unsupported); return; }
    }
    const qint64 size = file.size();
    if (size > StreamCache::capBytes || QStorageInfo(directory).bytesAvailable() < size + minimumFreeBytes) {
        out.fail(GrowingFile::TooLarge); // the caller streams this one directly
        return;
    }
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
        const qint64 got = file.readAt(cursor, buffer.data(), length);
        if (got <= 0) { out.fail(GrowingFile::TransferFailure); return; }
        if (!out.write(cursor, buffer.constData(), got)) { out.fail(GrowingFile::WriteFailure); return; }
        cursor += got;
        afterJump = false;
    }
}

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
    qint64 written = 0;
    bool failedWrite = false;
    const auto onOutput = [&](const QByteArray &data) {
        if (failedWrite || out.isCancelled()) return;
        out.setReady(-1); // the first output proves the command works; a no-op afterwards
        if (!out.write(written, data.constData(), data.size())) { failedWrite = true; return; }
        written += data.size();
    };
    int status = -1;
    const bool ran = client.exec(command, QByteArray(), onOutput, &status, &error, out.cancelFlag());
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
    for (QThread *thread : m_threads) {
        if (!thread->wait(35000)) { thread->terminate(); thread->wait(); }
        delete thread;
    }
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
        const GrowingFile::State state = m_active->file.snapshot().state;
        if (state == GrowingFile::Opening || state == GrowingFile::Ready) {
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
