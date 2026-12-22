#include "coverprovider.h"

#include "coverart.h"
#include "onlinemeta.h"
#include "sources.h"
#include "sshclient.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QStandardPaths>
#include <atomic>
#include <memory>

namespace {
constexpr int storedSize = 512;
constexpr qint64 maxCoverBytes = 8 * 1024 * 1024;

QMutex remoteMutex;
std::unique_ptr<SshClient> remoteClient;
QString remoteClientSource;
QSet<QString> failedKeys;
std::atomic<unsigned> coverRevision{0};
unsigned failedKeysRevision = 0; // accessed only under remoteMutex

struct Request {
    QString sourceId, path, artist, album;
};

// Image ids are opaque hashes so that paths and tags never show up in URLs or log messages.
QMutex requestsMutex;
QHash<QString, Request> requestsById;

bool decode(const QString &id, Request *request)
{
    QMutexLocker lock(&requestsMutex);
    const auto it = requestsById.constFind(id.section(QLatin1Char('/'), 0, 0));
    if (it == requestsById.constEnd()) return false;
    *request = it.value();
    return true;
}

// Albums without artwork are answered with a 1x1 transparent image so that QML gets no "failed to get image" warning.
QImage noCover(QSize *size)
{
    QImage image(1, 1, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    if (size) *size = image.size();
    return image;
}

QString cachePath(const QString &key)
{
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    dir.mkpath(QStringLiteral("covers"));
    return dir.filePath(QStringLiteral("covers/") + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg"));
}

bool onlineCoversEnabled()
{
    AppSettings settings;
    return settings.value(QStringLiteral("online/covers"), false).toBool();
}

// Online lookups that failed without an answer (timeout, no network), by album; not retried for an hour.
QMutex onlineFailuresMutex;
QHash<QString, QDateTime> onlineFailures;
constexpr int onlineFailureRetrySeconds = 3600;

// Online lookup (opt-in) with a disk cache of misses: an album without a cover is not asked for again for a week.
QImage onlineCover(const QString &artist, const QString &album, QImage (*decode)(const QByteArray &))
{
    const QString albumText = artist + QLatin1Char('\n') + album;
    const QString miss = cachePath(QStringLiteral("online-miss\n") + albumText) + QStringLiteral(".miss");
    const QFileInfo missInfo(miss);
    if (missInfo.exists() && missInfo.lastModified().secsTo(QDateTime::currentDateTime()) < 7 * 24 * 3600) return {};
    {
        QMutexLocker lock(&onlineFailuresMutex);
        const auto failure = onlineFailures.constFind(albumText);
        if (failure != onlineFailures.constEnd() && failure.value().secsTo(QDateTime::currentDateTime()) < onlineFailureRetrySeconds) return {};
    }
    bool definitive = false;
    const QByteArray bytes = fetchOnlineCover(artist, album, &definitive);
    const QImage image = bytes.isEmpty() ? QImage() : decode(bytes);
    if (image.isNull() && definitive) {
        QFile f(miss);
        if (f.open(QIODevice::WriteOnly)) f.write("-");
    } else if (image.isNull()) {
        QMutexLocker lock(&onlineFailuresMutex);
        onlineFailures.insert(albumText, QDateTime::currentDateTime());
    }
    return image;
}

QImage scaled(const QByteArray &data)
{
    QImage image;
    if (!image.loadFromData(data)) return {};
    if (image.width() > storedSize || image.height() > storedSize) image = image.scaled(storedSize, storedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

void localCover(const QString &path, QImage *image)
{
    const QFileInfo info(path);
    const QStringList names = folderCoverNames();
    const QFileInfoList files = info.dir().entryInfoList(QDir::Files | QDir::Readable);
    for (const QString &wanted : names) {
        for (const QFileInfo &file : files) {
            if (file.fileName().compare(wanted, Qt::CaseInsensitive) != 0 || file.size() > maxCoverBytes) continue;
            QFile f(file.absoluteFilePath());
            if (f.open(QIODevice::ReadOnly)) { *image = scaled(f.readAll()); if (!image->isNull()) return; }
        }
    }
    QFile track(path);
    if (track.open(QIODevice::ReadOnly)) *image = scaled(embeddedPicture(track, path));
}

// A server that could not be reached is not tried again for a minute. Every try can block the single image reader
// thread for the connect timeout, and with an unreachable server each album would otherwise wait its own turn, which
// kept the covers of reachable sources on the note for minutes after a rescan.
QHash<QString, qint64> connectFailures; // source id -> time of the last failed connection (ms since epoch); under remoteMutex
constexpr qint64 connectRetryMs = 60 * 1000;

// A session idle for this long is probably dropped by the server or a NAT: start a fresh one instead of using it.
qint64 remoteClientLastUse = 0; // ms since epoch; under remoteMutex
constexpr qint64 sessionIdleMs = 30 * 1000;

bool remoteSession(const QString &sourceId, SshClient **client)
{
    if (remoteClient && QDateTime::currentMSecsSinceEpoch() - remoteClientLastUse > sessionIdleMs) remoteClient.reset();
    if (!remoteClient || remoteClientSource != sourceId) {
        remoteClient.reset();
        SftpSource source;
        if (!SourceStore::findSource(sourceId, &source) || !source.enabled) return false;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - connectFailures.value(sourceId, 0) < connectRetryMs) return false;
        std::unique_ptr<SshClient> fresh(new SshClient);
        QString error;
        if (fresh->open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) != SshClient::Ok
            || !fresh->openSftp(&error)) {
            connectFailures.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
            return false;
        }
        connectFailures.remove(sourceId);
        remoteClient = std::move(fresh);
        remoteClientSource = sourceId;
    }
    remoteClientLastUse = QDateTime::currentMSecsSinceEpoch();
    *client = remoteClient.get();
    return true;
}

QImage remoteCover(const QString &sourceId, const QString &path)
{
    SshClient *client = nullptr;
    if (!remoteSession(sourceId, &client)) return {};
    QString error;
    const QString folderPrefix = path.left(path.lastIndexOf(QLatin1Char('/')) + 1);
    QVector<SftpEntry> entries;
    const QString folder = folderPrefix.isEmpty() ? QStringLiteral(".") : folderPrefix;
    if (!client->listDirectory(folder, &entries, &error)) {
        // The session may have gone stale: connect once more and retry before giving up on this album.
        remoteClient.reset();
        client = nullptr;
        entries.clear();
        if (!remoteSession(sourceId, &client) || !client->listDirectory(folder, &entries, &error)) {
            remoteClient.reset();
            return {};
        }
    }
    for (const QString &wanted : folderCoverNames()) {
        for (const SftpEntry &entry : entries) {
            if (entry.isDir || entry.size > maxCoverBytes || entry.name.compare(wanted, Qt::CaseInsensitive) != 0) continue;
            SshClient::File file;
            if (!client->openFile(folderPrefix + entry.name, &file, &error)
                || file.size() <= 0 || file.size() > maxCoverBytes) continue;
            QByteArray data(int(file.size()), Qt::Uninitialized);
            qint64 got = 0;
            while (got < data.size()) {
                const qint64 n = file.readAt(got, data.data() + got, data.size() - got);
                if (n <= 0) break;
                got += n;
            }
            if (got == data.size()) {
                const QImage image = scaled(data);
                if (!image.isNull()) return image;
            }
        }
    }
    SshClient::File file;
    if (!client->openFile(path, &file, &error)) return {};
    RemoteFileDevice device(&file);
    return scaled(embeddedPicture(device, path));
}
}

CoverProvider::CoverProvider() : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading) {}

QString CoverProvider::makeId(const QString &sourceId, const QString &path, const QString &artist, const QString &album)
{
    const QString text = sourceId + QLatin1Char('\n') + path + QLatin1Char('\n') + artist + QLatin1Char('\n') + album;
    const QString id = QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex());
    QMutexLocker lock(&requestsMutex);
    requestsById.insert(id, {sourceId, path, artist, album});
    // A rescan must bypass Qt Quick's cached transparent placeholder as well as our miss cache.
    return id + QLatin1Char('/') + QString::number(coverRevision.load());
}

void CoverProvider::retryMissingCovers()
{
    ++coverRevision;
}

namespace {
// One cover per album: the key is the folder (or source + folder) plus the album name.
QString albumKey(const Request &request)
{
    return request.sourceId + QLatin1Char('\n') + request.path.section(QLatin1Char('/'), 0, -2) + QLatin1Char('\n') + request.artist + QLatin1Char('\n') + request.album;
}
}

QString CoverProvider::cachedFile(const QString &imageUrl)
{
    const QString prefix = QStringLiteral("image://cover/");
    if (!imageUrl.startsWith(prefix)) return QString();
    Request request;
    if (!decode(imageUrl.mid(prefix.size()), &request)) return QString();
    const QString file = cachePath(albumKey(request));
    return QFile::exists(file) ? file : QString();
}

QImage CoverProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    Request request;
    if (!decode(id, &request)) return noCover(size);
    const QString key = albumKey(request);
    QImage image;
    const QString file = cachePath(key);
    if (QFile::exists(file)) image.load(file);
    if (image.isNull()) {
        {
            QMutexLocker lock(&remoteMutex);
            const unsigned revision = coverRevision.load();
            if (failedKeysRevision != revision) {
                failedKeys.clear();
                failedKeysRevision = revision;
            }
            if (!failedKeys.contains(key)) {
                if (request.sourceId.isEmpty()) localCover(request.path, &image);
                else image = remoteCover(request.sourceId, request.path);
                if (image.isNull()) failedKeys.insert(key);
            }
        }
        if (image.isNull() && onlineCoversEnabled()) image = onlineCover(request.artist, request.album, scaled);
        if (image.isNull()) return noCover(size);
        image.save(file, "JPEG", 85);
    }
    if (requestedSize.isValid() && (requestedSize.width() < image.width() || requestedSize.height() < image.height()))
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size) *size = image.size();
    return image;
}
