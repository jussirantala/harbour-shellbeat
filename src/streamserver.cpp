#include "streamserver.h"

#include "httprange.h"
#include "mp4boxes.h"
#include "sshclient.h"
#include "transcode.h"

#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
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

// Streams ffmpeg's Ogg Opus output to the player. The headers are sent only with the first output so that a failing
// command can still be answered with an error. Leaving the loop closes the SSH channel, which ends ffmpeg.
void serveTranscoded(QTcpSocket &socket, bool headOnly, const SftpSource &source, const QString &path, int kbps,
                     double startSeconds, const QThread *thread)
{
    const QByteArray command = ffmpegTranscodeCommand(path, startSeconds, kbps);
    if (command.isEmpty()) { reply(socket, 400, "Bad Request"); return; }
    const QByteArray head = "HTTP/1.1 200 OK\r\nContent-Type: audio/ogg\r\nAccept-Ranges: none\r\nConnection: close\r\n\r\n";
    if (headOnly) { socket.write(head); socket.waitForBytesWritten(5000); return; }
    SshClient client;
    QString error;
    if (client.open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) != SshClient::Ok) {
        reply(socket, 502, "Bad Gateway");
        return;
    }
    std::atomic_bool cancel{false};
    bool started = false;
    const auto onOutput = [&](const QByteArray &data) {
        if (cancel.load()) return;
        if (!started) { socket.write(head); started = true; }
        socket.write(data);
        // Bounded buffering: wait for the player to consume. A closed player connection or a stop cancels the command.
        for (;;) {
            socket.waitForReadyRead(0); // the player sends nothing more, so any readable event is the disconnect
            socket.readAll();
            if (thread->isInterruptionRequested() || socket.state() != QAbstractSocket::ConnectedState) { cancel = true; return; }
            if (socket.bytesToWrite() == 0) return;
            socket.waitForBytesWritten(200);
        }
    };
    int status = -1;
    const bool ran = client.exec(command, QByteArray(), onOutput, &status, &error, &cancel);
    if (cancel.load()) return;
    if (!started) { reply(socket, 502, "Bad Gateway"); return; }
    if (!ran || status != 0) { socket.abort(); return; } // truncated: let the player see a broken stream
    socket.waitForBytesWritten(5000);
    socket.disconnectFromHost();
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
        if (entry.kbps > 0) {
            serveTranscoded(socket, parts.at(0) == "HEAD", source, entry.path, entry.kbps, startSeconds, this);
            return;
        }
        SshClient client;
        QString error;
        if (client.open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) != SshClient::Ok
            || !client.openSftp(&error)) {
            reply(socket, 502, "Bad Gateway");
            return;
        }
        SshClient::File file;
        if (!client.openFile(entry.path, &file, &error)) { reply(socket, 404, "Not Found"); return; }
        if (isMp4AudioFile(QFileInfo(entry.path).suffix().toLower())) {
            RemoteFileDevice device(&file);
            if (!hasMp4Initialization(device)) { reply(socket, 415, "Unsupported Media Type"); return; }
        }
        const ByteRange range = parseRangeHeader(rangeHeader, file.size());
        if (range.kind == ByteRange::Unsatisfiable) {
            reply(socket, 416, "Range Not Satisfiable", "Content-Range: bytes */" + QByteArray::number(file.size()) + "\r\n");
            return;
        }
        qint64 start = 0, end = file.size() - 1;
        const bool partial = range.kind == ByteRange::Partial;
        if (partial) { start = range.start; end = range.end; }
        QByteArray head = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
        head += "Content-Type: " + contentType(entry.path) + "\r\nAccept-Ranges: bytes\r\nConnection: close\r\n";
        head += "Content-Length: " + QByteArray::number(end - start + 1) + "\r\n";
        if (partial) head += "Content-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/" + QByteArray::number(file.size()) + "\r\n";
        head += "\r\n";
        socket.write(head);
        if (parts.at(0) == "GET") {
            QByteArray chunk(128 * 1024, Qt::Uninitialized);
            for (qint64 at = start; at <= end;) {
                if (isInterruptionRequested() || socket.state() != QAbstractSocket::ConnectedState) return; // player seeked or stopped
                const qint64 got = file.readAt(at, chunk.data(), qMin<qint64>(chunk.size(), end - at + 1));
                if (got <= 0) { socket.abort(); return; }
                socket.write(chunk.constData(), got);
                if (!socket.waitForBytesWritten(30000)) return; // bounded buffering: wait for the player to consume
                at += got;
            }
        }
        socket.waitForBytesWritten(5000);
        socket.disconnectFromHost();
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
    return listen(QHostAddress::LocalHost, 0);
}

QUrl StreamServer::urlFor(const QString &sourceId, const QString &remotePath, int kbps, double startSeconds)
{
    if (!isListening()) return QUrl();
    QMutexLocker lock(&m_mutex);
    const QString key = sourceId + QLatin1Char('\n') + remotePath + QLatin1Char('\n') + QString::number(kbps);
    int number = m_ids.value(key, -1);
    if (number < 0) {
        number = m_entries.size();
        m_entries.append({sourceId, remotePath, kbps});
        m_ids.insert(key, number);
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
    const QList<QThread *> threads = m_threads;
    for (QThread *thread : threads) thread->requestInterruption();
    for (QThread *thread : threads) thread->wait(35000);
}
