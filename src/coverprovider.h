#pragma once

#include <QQuickImageProvider>

// Album artwork on demand for QML ("image://cover/<id>"). Order: folder artwork (cover.jpg, folder.jpg, ...),
// then the picture embedded in the album's representative track. Results are scaled and cached on disk per album.
// Remote artwork is fetched over a reused SFTP session; nothing is downloaded until an album is shown.
class CoverProvider : public QQuickImageProvider
{
public:
    CoverProvider();
    static void retryMissingCovers();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
    // id for an album whose representative track is sourceId/path (sourceId empty for local files)
    // Path of the cached JPEG for a cover URL ("image://cover/..."), empty until the cover has been loaded once.
    static QString cachedFile(const QString &imageUrl);
    static QString makeId(const QString &sourceId, const QString &path, const QString &artist, const QString &album);
};
