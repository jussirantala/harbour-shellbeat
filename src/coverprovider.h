#pragma once

#include <QPair>
#include <QQuickImageProvider>
#include <QVector>

// Album artwork on demand for QML ("image://cover/<id>"). Order: folder artwork (cover.jpg, folder.jpg, ...),
// then a picture embedded in one of the album's tracks, then (if enabled) an online lookup. Results are scaled and cached on disk per album.
// Remote artwork is fetched over a reused SFTP session; nothing is downloaded until an album is shown.
class CoverProvider : public QQuickImageProvider
{
public:
    CoverProvider();
    static void retryMissingCovers();
    // The login or address of a source changed: drop the reused session and the memory of a failed connection, so the
    // next cover is fetched with the new settings.
    static void forgetSource(const QString &sourceId);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
    // id for an album whose representative track is sourceId/path (sourceId empty for local files)
    // Path of the cached JPEG for a cover URL ("image://cover/..."), empty until the cover has been loaded once.
    static QString cachedFile(const QString &imageUrl);
    static QString makeId(const QString &sourceId, const QString &path, const QString &artist, const QString &album);
    // id for an album that may take its cover from any of the members (sourceId, path), in the given order: folder artwork
    // next to any member first, then a picture embedded in any member. cacheKey identifies the album for the disk cache.
    static QString makeAlbumId(const QString &cacheKey, const QVector<QPair<QString, QString>> &members, const QString &artist, const QString &album);
};
