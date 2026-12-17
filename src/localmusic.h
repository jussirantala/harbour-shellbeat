#pragma once

#include <QIODevice>
#include <QStringList>
#include <QVector>

struct LocalTrack {
    QString path;
    QString title;
    QString artist;
    QString album;
    int number = 0; // track number within the album; 0 when unknown
    int year = 0; // 0 when unknown
    int durationSeconds = 0; // 0 when unknown
    int bitrate = 0; // bits per second
    int sampleRate = 0; // Hz
    bool lossless = false;
    bool hasAudioProperties = false; // distinguishes legacy cache entries from a failed probe
    bool needsMetadataRefresh = false; // legacy cache row without a year probe
    QString sourceId; // empty for local files, otherwise the id of the SFTP source
    qint64 size = 0;  // remote files only
    qint64 mtime = 0; // remote files only (seconds since epoch)
};

struct LocalScan {
    QVector<LocalTrack> tracks;
    int unavailableFolders = 0;
};

LocalScan scanLocalMusic(const QStringList &folders);

// Tag reading for a single file (mp3, flac, m4a/aac, ogg/opus). Missing fields stay empty; title falls back to the file name.
LocalTrack readLocalTrack(const QString &path);

// Same as readLocalTrack for any seekable device (e.g. a remote file reader); path only selects the format by suffix.
LocalTrack readTrackFromDevice(QIODevice &device, const QString &path);
int parseTagYear(const QString &text);
bool isMusicFileName(const QString &name);

// Case-insensitive ordering with the empty ("unknown") name last.
bool nameLess(const QString &a, const QString &b);

// Grouping over a scan. An empty name stands for "Unknown artist" / "Unknown album".
// Tracks of an album are sorted by track number (unnumbered last), then title.
// Names are sorted case-insensitively with the unknown entry last.
QStringList artistNames(const LocalScan &scan);
QStringList albumNames(const LocalScan &scan, const QString &artist);
QVector<int> trackRows(const LocalScan &scan, const QString &artist, const QString &album);

// Maps every row to its best directly matching copy, or itself.
QVector<int> duplicateWinners(const QVector<LocalTrack> &tracks);
