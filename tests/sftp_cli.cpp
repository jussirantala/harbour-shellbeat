// Integration check against a real SFTP server; nothing is hard-coded.
// Environment: SB_HOST, SB_PORT (22), SB_USER, SB_KEY (private key file) or SB_PASSWORD, SB_ROOT (remote folder),
// optional SB_PASSPHRASE, SB_PROBE_PREFIX (shell prefix that puts ffprobe on PATH), SB_TRUST=1 (accept and pin the presented host key; otherwise the run stops after
// printing the fingerprint), SB_EXPECT_FINGERPRINT (SHA256:...).
// It connects, lists, scans in both modes, reads byte ranges and fetches the same ranges through the loopback
// HTTP Range server, then checks that bad tokens and unsatisfiable ranges are refused.

#include "ffprobe.h"
#include "sftpscanner.h"
#include "sources.h"
#include "streamserver.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

namespace {
int failures = 0;
QString envText(const char *name) { return QString::fromLocal8Bit(qgetenv(name)); }
void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    if (!ok) ++failures;
}

// The server lives in this thread, so the client side must keep the event loop running.
QByteArray httpGet(quint16 port, const QByteArray &path, const QByteArray &range, QByteArray *head)
{
    QTcpSocket socket;
    socket.connectToHost("127.0.0.1", port);
    QByteArray all;
    QElapsedTimer timer;
    timer.start();
    bool sent = false;
    while (timer.elapsed() < 20000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!sent && socket.state() == QAbstractSocket::ConnectedState) {
            socket.write("GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" + (range.isEmpty() ? QByteArray() : "Range: " + range + "\r\n") + "\r\n");
            sent = true;
        }
        all += socket.readAll();
        if (sent && socket.state() == QAbstractSocket::UnconnectedState) break;
    }
    all += socket.readAll();
    const int split = all.indexOf("\r\n\r\n");
    if (split < 0) { *head = all; return {}; }
    *head = all.left(split);
    return all.mid(split + 4);
}
}

int main(int argc, char **argv)
{
    // Keep settings, keys and the cache out of the real profile.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + "/config").toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + "/data").toUtf8());
    QCoreApplication app(argc, argv);
    app.setOrganizationName("shellbeat-test");
    app.setApplicationName("sftp_cli");

    const QString host = envText("SB_HOST");
    const QString user = envText("SB_USER");
    const QString root = envText("SB_ROOT");
    const int port = qEnvironmentVariableIsSet("SB_PORT") ? qEnvironmentVariableIntValue("SB_PORT") : 22;
    if (host.isEmpty() || user.isEmpty() || root.isEmpty()) {
        std::fprintf(stderr, "Set SB_HOST, SB_USER, SB_ROOT and SB_KEY or SB_PASSWORD (see the header of sftp_cli.cpp)\n");
        return 2;
    }
    SftpSource source;
    source.id = SourceStore::newId();
    source.name = "cli";
    source.host = host;
    source.port = port;
    source.user = user;
    source.root = root;
    source.useKey = qEnvironmentVariableIsSet("SB_KEY");
    if (source.useKey) {
        const QString error = SourceStore::importKey(source.id, envText("SB_KEY"));
        check(error.isEmpty(), "key import into private dir: " + error);
        if (!error.isEmpty()) return 1;
        SourceStore::writeSecret(source.id, "passphrase", envText("SB_PASSPHRASE"));
    } else {
        SourceStore::writeSecret(source.id, "password", envText("SB_PASSWORD"));
    }
    QVector<SftpSource> all{source};
    SourceStore::saveSources(all);

    // 1. host key handling
    {
        SshClient client;
        QString error;
        const auto status = client.open(SourceStore::targetFor(source), QString(), &error);
        check(status == SshClient::HostKeyUnknown, "unknown host key stops before authentication");
        std::printf("host key %s\n", qPrintable(client.hostKeyFingerprint()));
        const QString expect = envText("SB_EXPECT_FINGERPRINT");
        if (!expect.isEmpty()) check(expect == client.hostKeyFingerprint(), "fingerprint matches SB_EXPECT_FINGERPRINT");
        if (envText("SB_TRUST") != "1") { std::puts("not trusting (set SB_TRUST=1)"); return failures ? 1 : 0; }
        SourceStore::trustFingerprint(host, port, client.hostKeyFingerprint());
        SshClient wrong;
        check(wrong.open(SourceStore::targetFor(source), "SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", &error) == SshClient::HostKeyMismatch,
              "changed host key is refused");
    }
    const QString trusted = SourceStore::trustedFingerprint(host, port);

    // 2. connect, list, ranges
    SshClient client;
    QString error;
    check(client.open(SourceStore::targetFor(source), trusted, &error) == SshClient::Ok, "connect + authenticate " + error);
    check(client.openSftp(&error), "sftp subsystem " + error);
    QVector<SftpEntry> entries;
    check(client.listDirectory(root, &entries, &error), "list root " + error);
    std::printf("root has %d entries\n", entries.size());
    const QByteArray probePrefix = qgetenv("SB_PROBE_PREFIX");
    int cmd = -1;
    check(client.exec(ffprobeCheckCommand(probePrefix), QByteArray(), [](const QByteArray &) {}, &cmd, &error), "exec works " + error);
    std::printf("ffprobe on server: %s\n", cmd == 0 ? "yes" : "no");

    // 3. scans in both modes (fresh in-memory cache each)
    QString firstMusic;
    qint64 firstSize = 0;
    for (int mode = 0; mode < 2; ++mode) {
        source.scanMode = mode;
        TrackCache cache(":memory:");
        QElapsedTimer timer;
        timer.start();
        const SourceScanResult r = scanSftpSource(source, SourceStore::targetFor(source), trusted, cache, [](const QString &) {}, nullptr, probePrefix);
        std::printf("scan mode %d -> result mode %d, %d tracks, %lld tag bytes, %lld ms, error '%s'\n", mode, int(r.mode),
                    int(r.tracks.size()), r.tagBytesRead, timer.elapsed(), qPrintable(r.error));
        check(r.error.isEmpty() && !r.tracks.isEmpty(), QString("scan mode %1 found tracks").arg(mode));
        if (mode == 1) check(r.mode == SourceScanResult::ModeSftp, "SFTP-only scan used partial reads");
        if (mode == 0 && cmd == 0) check(r.mode == SourceScanResult::ModeServer || r.mode == SourceScanResult::ModeMixed, "automatic scan used the server");
        for (const LocalTrack &t : r.tracks) {
            std::printf("  track: artist='%s' album='%s' title='%s' no=%d dur=%ds size=%lld\n", qPrintable(t.artist), qPrintable(t.album),
                        qPrintable(t.title), t.number, t.durationSeconds, t.size);
            if (firstMusic.isEmpty()) { firstMusic = t.path; firstSize = t.size; }
        }
        // second scan with the same cache must not re-read anything
        const SourceScanResult again = scanSftpSource(source, SourceStore::targetFor(source), trusted, cache, [](const QString &) {}, nullptr);
        check(again.mode == SourceScanResult::ModeCached && again.filesUpdated == 0 && again.tracks.size() == r.tracks.size(), "rescan skips unchanged files");
    }
    if (firstMusic.isEmpty()) return 1;

    // 4. range reads over SFTP vs over the loopback HTTP server
    SshClient::File file;
    check(client.openFile(firstMusic, &file, &error), "open file " + error);
    QByteArray head(100, 0), mid(100, 0), tail(100, 0);
    const qint64 midOffset = firstSize / 2, tailOffset = firstSize - 100;
    check(file.readAt(0, head.data(), 100) == 100, "read head");
    check(file.readAt(midOffset, mid.data(), 100) == 100, "read middle");
    check(file.readAt(tailOffset, tail.data(), 100) == 100, "read tail");
    check(file.readAt(firstSize, head.data(), 10) == 0, "read at end is empty");
    std::printf("read 3 x 100 bytes of %lld\n", firstSize);

    StreamServer server;
    check(server.start(), "stream server listens");
    check(server.serverAddress() == QHostAddress(QHostAddress::LocalHost), "listens on 127.0.0.1 only");
    const QUrl url = server.urlFor(source.id, firstMusic);
    const QByteArray path = url.path().toUtf8();
    QByteArray responseHead;
    QByteArray body = httpGet(server.serverPort(), path, "bytes=0-99", &responseHead);
    check(responseHead.startsWith("HTTP/1.1 206") && body == head, "HTTP 206 head bytes equal SFTP bytes");
    body = httpGet(server.serverPort(), path, "bytes=" + QByteArray::number(midOffset) + "-" + QByteArray::number(midOffset + 99), &responseHead);
    check(responseHead.startsWith("HTTP/1.1 206") && responseHead.contains("Content-Range: bytes " + QByteArray::number(midOffset)) && body == mid, "HTTP 206 middle bytes equal SFTP bytes");
    body = httpGet(server.serverPort(), path, "bytes=-100", &responseHead);
    check(responseHead.startsWith("HTTP/1.1 206") && body == tail, "HTTP suffix range equals tail");
    body = httpGet(server.serverPort(), path, "bytes=" + QByteArray::number(firstSize) + "-", &responseHead);
    check(responseHead.startsWith("HTTP/1.1 416"), "unsatisfiable range -> 416");
    body = httpGet(server.serverPort(), path, "", &responseHead);
    check(responseHead.startsWith("HTTP/1.1 200") && body.size() == firstSize, "full GET returns the whole file");
    // Data saver: the server transcodes to Ogg Opus; the cache stores the output while ffmpeg runs ahead of this reader.
    const QUrl opusUrl = server.urlFor(source.id, firstMusic, 64, 0);
    body = httpGet(server.serverPort(), opusUrl.path().toUtf8(), "", &responseHead);
    if (responseHead.startsWith("HTTP/1.1 200")) {
        check(body.startsWith("OggS") && body.size() > 10000, "transcoded stream is Ogg Opus: " + QString::number(body.size()) + " bytes");
        const QUrl later = server.urlFor(source.id, firstMusic, 64, 100);
        QByteArray laterBody = httpGet(server.serverPort(), later.path().toUtf8() + "?" + later.query().toUtf8(), "", &responseHead);
        check(laterBody.startsWith("OggS") && laterBody.size() < body.size(), "transcode with a start offset is shorter");
    } else {
        std::printf("skip transcode check (server answered %s)\n", responseHead.left(12).constData());
    }
    const QByteArray badPath = "/00000000000000000000000000000000/0.mp3";
    httpGet(server.serverPort(), badPath, "", &responseHead);
    check(responseHead.startsWith("HTTP/1.1 404"), "wrong token -> 404");
    return failures ? 1 : 0;
}
