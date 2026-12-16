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
#include <memory>

namespace {
constexpr int storedSize = 512;
constexpr qint64 maxCoverBytes = 8 * 1024 * 1024;

QMutex remoteMutex;
std::unique_ptr<SshClient> remoteClient;
QString remoteClientSource;
QSet<QString> failedKeys; // albums without artwork in this session

struct Request {
    QString sourceId, path, artist, album;
};

// Image ids are opaque hashes so that paths and tags never show up in URLs or log messages.
QMutex requestsMutex;
QHash<QString, Request> requestsById;

bool decode(const QString &id, Request *request)
{
    QMutexLocker lock(&requestsMutex);
    const auto it = requestsById.constFind(id);
    if (it == requestsById.constEnd()) return false;
    *request = it.value();
    return true;
}

// Albums without artwork are answered with a 1x1 transparent image so that QML gets no "failed to get image" warning.
QImage noCover(QSize *size)
{
    QImage image(1, 1, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    *size = image.size();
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

// Online lookup (opt-in) with a disk cache of misses: an album without a cover is not asked for again for a week.
QImage onlineCover(const QString &artist, const QString &album, QImage (*decode)(const QByteArray &))
{
    const QString miss = cachePath(QStringLiteral("online-miss\n") + artist + QLatin1Char('\n') + album) + QStringLiteral(".miss");
    const QFileInfo missInfo(miss);
    if (missInfo.exists() && missInfo.lastModified().secsTo(QDateTime::currentDateTime()) < 7 * 24 * 3600) return {};
    bool definitive = false;
    const QByteArray bytes = fetchOnlineCover(artist, album, &definitive);
    const QImage image = bytes.isEmpty() ? QImage() : decode(bytes);
    if (image.isNull() && definitive) {
        QFile f(miss);
        if (f.open(QIODevice::WriteOnly)) f.write("-");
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

bool remoteSession(const QString &sourceId, SshClient **client)
{
    if (!remoteClient || remoteClientSource != sourceId) {
        remoteClient.reset();
        SftpSource source;
        if (!SourceStore::findSource(sourceId, &source)) return false;
        std::unique_ptr<SshClient> fresh(new SshClient);
        QString error;
        if (fresh->open(SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port), &error) != SshClient::Ok
            || !fresh->openSftp(&error))
            return false;
        remoteClient = std::move(fresh);
        remoteClientSource = sourceId;
    }
    *client = remoteClient.get();
    return true;
}

QImage remoteCover(const QString &sourceId, const QString &path)
{
    SshClient *client = nullptr;
    if (!remoteSession(sourceId, &client)) return {};
    QString error;
    const QString folder = path.section(QLatin1Char('/'), 0, -2);
    QVector<SftpEntry> entries;
    if (!client->listDirectory(folder.isEmpty() ? QStringLiteral("/") : folder, &entries, &error)) {
        remoteClient.reset();
        return {};
    }
    for (const QString &wanted : folderCoverNames()) {
        for (const SftpEntry &entry : entries) {
            if (entry.isDir || entry.size > maxCoverBytes || entry.name.compare(wanted, Qt::CaseInsensitive) != 0) continue;
            SshClient::File file;
            if (!client->openFile(folder + QLatin1Char('/') + entry.name, &file, &error)) continue;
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
    return id;
}

QImage CoverProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    Request request;
    if (!decode(id, &request)) return noCover(size);
    // One cover per album: the key is the folder (or source + folder) plus the album name.
    const QString key = request.sourceId + QLatin1Char('\n') + request.path.section(QLatin1Char('/'), 0, -2) + QLatin1Char('\n') + request.artist + QLatin1Char('\n') + request.album;
    QImage image;
    const QString file = cachePath(key);
    if (QFile::exists(file)) image.load(file);
    if (image.isNull()) {
        bool localFailed = false;
        {
            QMutexLocker lock(&remoteMutex);
            localFailed = failedKeys.contains(key);
            if (!localFailed) {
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
    *size = image.size();
    return image;
}
