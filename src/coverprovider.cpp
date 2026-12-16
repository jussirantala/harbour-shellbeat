#include "coverprovider.h"

#include "coverart.h"
#include "sources.h"
#include "sshclient.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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

bool decode(const QString &id, Request *request)
{
    const QStringList parts = QString::fromUtf8(QByteArray::fromHex(id.toLatin1())).split(QLatin1Char('\n'));
    if (parts.size() != 4) return false;
    *request = {parts.at(0), parts.at(1), parts.at(2), parts.at(3)};
    return !request->path.isEmpty();
}

QString cachePath(const QString &key)
{
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    dir.mkpath(QStringLiteral("covers"));
    return dir.filePath(QStringLiteral("covers/") + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg"));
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
    return QString::fromLatin1((sourceId + QLatin1Char('\n') + path + QLatin1Char('\n') + artist + QLatin1Char('\n') + album).toUtf8().toHex());
}

QImage CoverProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    Request request;
    if (!decode(id, &request)) return {};
    // One cover per album: the key is the folder (or source + folder) plus the album name.
    const QString key = request.sourceId + QLatin1Char('\n') + request.path.section(QLatin1Char('/'), 0, -2) + QLatin1Char('\n') + request.artist + QLatin1Char('\n') + request.album;
    QImage image;
    const QString file = cachePath(key);
    if (QFile::exists(file)) image.load(file);
    if (image.isNull()) {
        QMutexLocker lock(&remoteMutex);
        if (failedKeys.contains(key)) return {};
        if (request.sourceId.isEmpty()) localCover(request.path, &image);
        else image = remoteCover(request.sourceId, request.path);
        if (image.isNull()) { failedKeys.insert(key); return {}; }
        image.save(file, "JPEG", 85);
    }
    if (requestedSize.isValid() && (requestedSize.width() < image.width() || requestedSize.height() < image.height()))
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    *size = image.size();
    return image;
}
