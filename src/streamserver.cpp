#include "streamserver.h"

#include "httprange.h"
#include "mp4boxes.h"
#include "socketwrite.h"
#include "sshclient.h"
#include "transcode.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>
#include <atomic>

namespace {
QByteArray randomToken()
{
    QFile random(QStringLiteral("/dev/urandom"));
    QByteArray bytes;
    if (random.open(QIODevice::ReadOnly)) bytes = random.read(16);
    return bytes.size() == 16 ? bytes.toHex() : QByteArray();
}

QByteArray contentType(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "mp3") return "audio/mpeg";
    if (suffix == "flac") return "audio/flac";
    if (suffix == "m4a") return "audio/mp4";
    if (suffix == "aac") return "audio/aac";
    if (suffix == "ogg") return "audio/ogg";
    if (suffix == "opus") return "audio/ogg";
    return "application/octet-stream";
}

void reply(QTcpSocket &socket, int code, const char *text, const QByteArray &extra = QByteArray())
{
    socket.write("HTTP/1.1 " + QByteArray::number(code) + " " + text + "\r\nConnection: close\r\nContent-Length: 0\r\n" + extra + "\r\n");
    socket.waitForBytesWritten(5000);
}

// True once the player has disconnected (it sends nothing after its request, so any readable event is the disconnect)
// or the server is shutting down.
bool playerGone(QTcpSocket &socket, const QThread *thread)
{
    socket.waitForReadyRead(0);
    socket.readAll();
    return thread->isInterruptionRequested() || socket.state() != QAbstractSocket::ConnectedState;
}

int statusFor(GrowingFile::Failure failure, const char **text)
{
    switch (failure) {
    case GrowingFile::NotFound: *text = "Not Found"; return 404;
    case GrowingFile::Unsupported: *text = "Unsupported Media Type"; return 415;
    default: *text = "Bad Gateway"; return 502;
    }
}

// Serves the Ogg Opus transcode that the cache job collects from ffmpeg. The socket buffer is bounded, so a paused
// player makes this thread wait with the connection open, while the cache job runs ahead of the player. The headers
// are sent only once the first output exists so that a failing command can still be answered with an error.
void serveTranscoded(QTcpSocket &socket, bool headOnly, StreamCache &cache, const StreamCache::Request &request, const QThread *thread)
{
    const QByteArray head = "HTTP/1.1 200 OK\r\nContent-Type: audio/ogg\r\nAccept-Ranges: none\r\nConnection: close\r\n\r\n";
    if (ffmpegTranscodeCommand(request.path, request.startSeconds, request.kbps).isEmpty()) { reply(socket, 400, "Bad Request"); return; }
    if (headOnly) { socket.write(head); socket.waitForBytesWritten(5000); return; }
    const std::shared_ptr<StreamJob> job = cache.acquire(request);
    if (!job) { reply(socket, 502, "Bad Gateway"); return; }
    const auto gone = [&] { return playerGone(socket, thread); };
    const GrowingFile::State state = job->file.waitReady(gone);
    if (state == GrowingFile::Cancelled || gone()) return;
    if (state != GrowingFile::Ready) { reply(socket, 502, "Bad Gateway"); return; }
    socket.write(head);
    QByteArray chunk(128 * 1024, Qt::Uninitialized);
    for (qint64 at = 0;;) {
        const qint64 got = job->file.read(at, chunk.data(), chunk.size(), gone);
        if (got == 0) break; // the whole stream was sent
        if (got < 0) { if (!gone()) socket.abort(); return; } // truncated: let the player see a broken stream
        if (!writeBounded(socket, chunk.constData(), got, thread)) return;
        at += got;
    }
    flushAndClose(socket, thread);
}

// Writes the response head and the requested part of the file; read(offset, buffer, length) supplies the bytes.
// read returns the bytes read, 0 or -1 on failure (the connection is dropped) and -2 when the player went away.
template <typename Reader>
void sendFile(QTcpSocket &socket, bool headOnly, const QString &path, qint64 size, const QByteArray &rangeHeader, const QThread *thread, Reader read)
{
    const ByteRange range = parseRangeHeader(rangeHeader, size);
    if (range.kind == ByteRange::Unsatisfiable) {
        reply(socket, 416, "Range Not Satisfiable", "Content-Range: bytes */" + QByteArray::number(size) + "\r\n");
        return;
    }
    qint64 start = 0, end = size - 1;
    const bool partial = range.kind == ByteRange::Partial;
    if (partial) { start = range.start; end = range.end; }
    QByteArray head = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    head += "Content-Type: " + contentType(path) + "\r\nAccept-Ranges: bytes\r\nConnection: close\r\n";
    head += "Content-Length: " + QByteArray::number(end - start + 1) + "\r\n";
    if (partial) head += "Content-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/" + QByteArray::number(size) + "\r\n";
    head += "\r\n";
    socket.write(head);
    if (!headOnly) {
        QByteArray chunk(128 * 1024, Qt::Uninitialized);
        for (qint64 at = start; at <= end;) {
            const qint64 got = read(at, chunk.data(), qMin<qint64>(chunk.size(), end - at + 1));
            if (got == -2) return; // the player seeked or stopped
            if (got <= 0) { socket.abort(); return; }
            if (!writeBounded(socket, chunk.constData(), got, thread)) return; // waits for the player, however long it pauses
            at += got;
        }
    }
    flushAndClose(socket, thread);
}

// Without a usable cache (or for a file too big for it) the file is read straight from the server as the player consumes it.
void serveDirect(QTcpSocket &socket, bool headOnly, const SftpSource &source, const QString &path, const QByteArray &rangeHeader, const QThread *thread)
{
    SshClient client;
    QString error;
    if (playerGone(socket, thread)) return;
    if (client.open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) != SshClient::Ok) {
        reply(socket, 502, "Bad Gateway");
        return;
    }
    if (playerGone(socket, thread)) return;
    if (!client.openSftp(&error)) { reply(socket, 502, "Bad Gateway"); return; }
    if (playerGone(socket, thread)) return;
    SshClient::File file;
    if (!client.openFile(path, &file, &error)) { reply(socket, 404, "Not Found"); return; }
    if (playerGone(socket, thread)) return;
    if (isMp4AudioFile(QFileInfo(path).suffix().toLower())) {
        RemoteFileDevice device(&file);
        if (!hasMp4Initialization(device)) { reply(socket, 415, "Unsupported Media Type"); return; }
        if (playerGone(socket, thread)) return;
    }
    sendFile(socket, headOnly, path, file.size(), rangeHeader, thread, [&](qint64 at, char *buffer, qint64 length) -> qint64 {
        if (thread->isInterruptionRequested() || socket.state() != QAbstractSocket::ConnectedState) return -2;
        return file.readAt(at, buffer, length);
    });
}

// Serves the file from the growing cache file, waiting for bytes that have not arrived yet.
void serveCached(QTcpSocket &socket, bool headOnly, StreamCache &cache, const StreamCache::Request &request, const QByteArray &rangeHeader, const QThread *thread)
{
    const std::shared_ptr<StreamJob> job = cache.acquire(request);
    if (!job) { serveDirect(socket, headOnly, request.source, request.path, rangeHeader, thread); return; }
    const auto gone = [&] { return playerGone(socket, thread); };
    const GrowingFile::State state = job->file.waitReady(gone);
    if (state == GrowingFile::Cancelled || (state == GrowingFile::Opening && gone())) return;
    if (state == GrowingFile::Failed) {
        const GrowingFile::Failure failure = job->file.failure();
        if (failure == GrowingFile::TooLarge || failure == GrowingFile::WriteFailure) {
            serveDirect(socket, headOnly, request.source, request.path, rangeHeader, thread);
            return;
        }
        const char *text = "";
        const int code = statusFor(failure, &text);
        reply(socket, code, text);
        return;
    }
    if (state != GrowingFile::Ready) return;
    sendFile(socket, headOnly, request.path, job->file.size(), rangeHeader, thread, [&](qint64 at, char *buffer, qint64 length) -> qint64 {
        const qint64 got = job->file.read(at, buffer, length, gone);
        return got < 0 && gone() ? -2 : got;
    });
}

class ConnectionThread : public QThread
{
public:
    ConnectionThread(qintptr handle, StreamServer *server) : m_handle(handle), m_server(server) {}

protected:
    void run() override
    {
        QTcpSocket socket;
        if (!socket.setSocketDescriptor(m_handle)) return;
        QByteArray request;
        while (!request.contains("\r\n\r\n")) {
            if (request.size() > 16384 || !socket.waitForReadyRead(10000)) { socket.abort(); return; }
            request += socket.readAll();
        }
        const QList<QByteArray> lines = request.left(request.indexOf("\r\n\r\n")).split('\n');
        const QList<QByteArray> parts = lines.value(0).trimmed().split(' ');
        if (parts.size() < 2 || (parts.at(0) != "GET" && parts.at(0) != "HEAD")) { reply(socket, 405, "Method Not Allowed"); return; }
        QByteArray rangeHeader;
        for (const QByteArray &line : lines.mid(1)) {
            const int colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == "range") rangeHeader = line.mid(colon + 1).trimmed();
        }
        QByteArray token;
        int number = 0;
        StreamServer::Entry entry;
        const int queryAt = parts.at(1).indexOf('?');
        const QByteArray urlPath = queryAt < 0 ? parts.at(1) : parts.at(1).left(queryAt);
        const double startSeconds = parseStartSeconds(queryAt < 0 ? QByteArray() : parts.at(1).mid(queryAt + 1));
        if (startSeconds < 0 || !parseStreamPath(urlPath, &token, &number) || !m_server->lookup(token, number, &entry)) {
            reply(socket, 404, "Not Found");
            return;
        }
        SftpSource source;
        if (!SourceStore::findSource(entry.sourceId, &source)) { reply(socket, 404, "Not Found"); return; }
        StreamCache::Request job;
        job.source = source;
        job.path = entry.path;
        job.kbps = entry.kbps;
        job.startSeconds = startSeconds;
        job.bytesPerSecond = entry.bytesPerSecond;
        if (entry.kbps > 0) serveTranscoded(socket, parts.at(0) == "HEAD", m_server->cache(), job, this);
        else serveCached(socket, parts.at(0) == "HEAD", m_server->cache(), job, rangeHeader, this);
    }

private:
    qintptr m_handle;
    StreamServer *m_server;
};
}

StreamServer::StreamServer(QObject *parent) : QTcpServer(parent) {}

bool StreamServer::start()
{
    m_token = randomToken();
    if (m_token.isEmpty()) return false;
    m_cache.setDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/stream")); // without it files are streamed directly
    return listen(QHostAddress::LocalHost, 0);
}

QUrl StreamServer::urlFor(const QString &sourceId, const QString &remotePath, int kbps, double startSeconds, qint64 bytesPerSecond)
{
    if (!isListening()) return QUrl();
    QMutexLocker lock(&m_mutex);
    const QString key = sourceId + QLatin1Char('\n') + remotePath + QLatin1Char('\n') + QString::number(kbps);
    int number = m_ids.value(key, -1);
    if (number < 0) {
        number = m_entries.size();
        m_entries.append({sourceId, remotePath, kbps, bytesPerSecond});
        m_ids.insert(key, number);
    } else if (bytesPerSecond > 0) {
        m_entries[number].bytesPerSecond = bytesPerSecond;
    }
    const QString suffix = kbps > 0 ? QStringLiteral("ogg") : QFileInfo(remotePath).suffix().toLower();
    QString name = QString::number(number);
    if (!suffix.isEmpty() && suffix.size() <= 5) name += QLatin1Char('.') + suffix;
    QUrl url;
    url.setScheme(QStringLiteral("http"));
    url.setHost(QStringLiteral("127.0.0.1"));
    url.setPort(serverPort());
    url.setPath(QLatin1Char('/') + QString::fromLatin1(m_token) + QLatin1Char('/') + name);
    if (kbps > 0 && startSeconds > 0) url.setQuery(QStringLiteral("ss=") + QString::number(startSeconds, 'f', 3));
    return url;
}

bool StreamServer::lookup(const QByteArray &token, int entry, Entry *out) const
{
    if (!tokensEqual(token, m_token)) return false;
    QMutexLocker lock(&m_mutex);
    if (entry < 0 || entry >= m_entries.size()) return false;
    *out = m_entries.at(entry);
    return true;
}

void StreamServer::incomingConnection(qintptr handle)
{
    auto *thread = new ConnectionThread(handle, this);
    m_threads.append(thread);
    connect(thread, &QThread::finished, this, [this, thread] {
        m_threads.removeOne(thread);
        thread->deleteLater();
    });
    thread->start();
}

StreamServer::~StreamServer()
{
    close();
    m_cache.shutdown(); // wakes readers that wait for data
    const QList<QThread *> threads = m_threads;
    for (QThread *thread : threads) thread->requestInterruption();
    // One shared deadline for the connection threads and the download threads; stragglers are left, never terminated.
    QElapsedTimer deadline;
    deadline.start();
    constexpr int shutdownMs = 20000;
    for (QThread *thread : threads) thread->wait(int(qMax<qint64>(0, shutdownMs - deadline.elapsed())));
    m_cache.waitForJobs(int(qMax<qint64>(0, shutdownMs - deadline.elapsed())));
}
