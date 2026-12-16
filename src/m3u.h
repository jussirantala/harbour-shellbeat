#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

struct M3uEntry {
    M3uEntry() = default;
    M3uEntry(const QString &location, const QString &title, const QString &artist, int durationSeconds)
        : location(location), title(title), artist(artist), durationSeconds(durationSeconds) {}
    QString location; // file path or sftp:// URI
    QString title;
    QString artist;
    int durationSeconds = 0;
};

// "sftp://host[:port]/path" with the path percent-encoded; never contains a user name.
QString sftpUri(const QString &host, int port, const QString &path);

// Extended M3U, UTF-8. Entries whose location contains a line break are skipped; line breaks and control
// characters in titles are replaced by spaces so that a tag cannot inject extra lines.
QByteArray buildM3u8(const QVector<M3uEntry> &entries);

// File name (without directory) for an exported playlist: "<name>.m3u8" with path separators and other
// troublesome characters replaced.
QString m3uFileName(const QString &playlistName);
