#include "lyricslookup.h"

#include "onlinemeta.h"
#include "sources.h"
#include "sshclient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
constexpr qint64 maxSidecarBytes = 1024 * 1024;

QString lyricsCacheKey(const TrackRef &ref, const QString &album, int duration)
{
    const QString text = ref.artist + QLatin1Char('\n') + ref.title + QLatin1Char('\n') + album + QLatin1Char('\n') + QString::number(duration);
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex());
}
}

void LyricsThread::run()
{
    QString text;
    if (ref.sourceId.isEmpty()) {
        QFile file(ref.path);
        if (file.open(QIODevice::ReadOnly)) text = embeddedLyricsText(file, ref.path);
        if (!text.trimmed().isEmpty()) {
            origin = QStringLiteral("embedded");
        } else {
            for (const QString &sidecar : lyricsSidecarPaths(ref.path)) {
                QFile f(sidecar);
                if (f.open(QIODevice::ReadOnly) && f.size() <= maxSidecarBytes) text = QString::fromUtf8(f.readAll());
                if (!text.trimmed().isEmpty()) {
                    origin = QStringLiteral("sidecar");
                    sidecarExtension = QLatin1Char('.') + QFileInfo(sidecar).suffix();
                    break;
                }
            }
        }
    } else {
        SftpSource source;
        SshClient client;
        QString error;
        if (SourceStore::findSource(ref.sourceId, &source) && source.enabled
            && client.open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) == SshClient::Ok
            && client.openSftp(&error)) {
            SshClient::File file;
            if (client.openFile(ref.path, &file, &error)) {
                RemoteFileDevice device(&file);
                text = embeddedLyricsText(device, ref.path);
            }
            if (!text.trimmed().isEmpty()) {
                origin = QStringLiteral("embedded");
            } else {
                for (const QString &sidecar : lyricsSidecarPaths(ref.path)) {
                    SshClient::File f;
                    if (!client.openFile(sidecar, &f, &error) || f.size() > maxSidecarBytes) continue;
                    QByteArray data(int(f.size()), Qt::Uninitialized);
                    qint64 got = 0;
                    while (got < data.size()) {
                        const qint64 n = f.readAt(got, data.data() + got, data.size() - got);
                        if (n <= 0) break;
                        got += n;
                    }
                    if (got == data.size()) text = QString::fromUtf8(data);
                    if (!text.trimmed().isEmpty()) {
                        origin = QStringLiteral("sidecar");
                        sidecarExtension = QLatin1Char('.') + QFileInfo(sidecar).suffix();
                        break;
                    }
                }
            }
        }
    }
    if (!text.trimmed().isEmpty()) {
        result = parseLyricsText(text);
        if (!result.isEmpty()) return;
        origin.clear();
        sidecarExtension.clear();
    }
    if (!online) return;
    // LRCLIB, cached on disk: hits forever, misses for three days.
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    dir.mkpath(QStringLiteral("lyrics"));
    const QString base = dir.filePath(QStringLiteral("lyrics/") + lyricsCacheKey(ref, album, durationSeconds));
    QByteArray json;
    QFile cached(base + QStringLiteral(".json"));
    if (cached.open(QIODevice::ReadOnly)) {
        json = cached.readAll();
    } else {
        const QFileInfo miss(base + QStringLiteral(".miss"));
        if (miss.exists() && miss.lastModified().secsTo(QDateTime::currentDateTime()) < 3 * 24 * 3600) return;
        askedOnline = true;
        int status = 0;
        json = httpsGet(lrclibGetUrl(ref.artist, ref.title, album, durationSeconds), &status, 15000, 2 * 1024 * 1024);
        Lyrics parsed;
        if (!json.isEmpty() && parseLrclibResponse(json, &parsed)) {
            QFile out(base + QStringLiteral(".json"));
            if (out.open(QIODevice::WriteOnly)) out.write(json);
        } else if (status == 404 || (status == 200 && !json.isEmpty())) {
            QFile out(base + QStringLiteral(".miss"));
            if (out.open(QIODevice::WriteOnly)) out.write("-");
        }
    }
    if (!json.isEmpty() && parseLrclibResponse(json, &result)) origin = QStringLiteral("online");
}

