#pragma once

#include <QHash>
#include <QIODevice>
#include <QSet>
#include <QStringList>
#include <QVector>

struct LocalTrack {
    QString path;
    QString title;
    QString artist;
    QString album;
    QString albumArtist;
    int number = 0; // track number within the album; 0 when unknown
    int year = 0; // 0 when unknown
    int durationSeconds = 0; // 0 when unknown
    int indexedDurationMs = 0; // complete local fragmented-MP4 segment timeline, when verified
    int bitrate = 0; // bits per second
    int sampleRate = 0; // Hz
    bool lossless = false;
    bool hasAudioProperties = false; // distinguishes legacy cache entries from a failed probe
    bool needsMetadataRefresh = false; // legacy cache row without a year or album artist probe
    QString sourceId; // empty for local files, otherwise the id of the SFTP source
    qint64 size = 0;  // bytes; a cached track is reused only while size and mtime are unchanged
    qint64 mtime = 0; // seconds since epoch
};

struct LocalScan {
    QVector<LocalTrack> tracks;
    int unavailableFolders = 0;
};

#include <atomic>

// True when a cached track still describes the file: same size and modification time, and it was read completely.
bool cachedTrackIsCurrent(const LocalTrack &cached, qint64 size, qint64 mtime);

// Reads the tags of every music file below the folders. A cancel flag that becomes true ends the scan early with the
// tracks read so far. Files whose entry in `cached` (by canonical path) is still current are not read again.
LocalScan scanLocalMusic(const QStringList &folders, const std::atomic_bool *cancel = nullptr,
                         const QHash<QString, LocalTrack> *cached = nullptr);

// Tag reading for a single file (mp3, flac, m4a/aac, ogg/opus). Missing fields stay empty; title falls back to the file name.
LocalTrack readLocalTrack(const QString &path);

// Same as readLocalTrack for any seekable device (e.g. a remote file reader); path only selects the format by suffix.
LocalTrack readTrackFromDevice(QIODevice &device, const QString &path);
int parseTagYear(const QString &text);
bool isMusicFileName(const QString &name);

// Case-insensitive ordering with the empty ("unknown") name last.
bool nameLess(const QString &a, const QString &b);

// Use the album credit for grouping and display, without replacing the track's performer.
QString albumCredit(const LocalTrack &track);

// Album identity over the visible scan. Artist lists retain track performers, but link to full albums.
class AlbumIndex
{
public:
    void rebuild(const LocalScan &scan);
    const QString &keyForRow(int row) const { return m_keysByRow.at(row); }
    QVector<int> rows(const QString &key) const { return m_rowsByKey.value(key); }
    QStringList keys() const { return m_sortedKeys; }
    QStringList keysForArtist(const QString &artist) const { return m_keysByArtist.value(artist); }

private:
    QVector<QString> m_keysByRow;
    QHash<QString, QVector<int>> m_rowsByKey;
    QStringList m_sortedKeys;
    QHash<QString, QStringList> m_keysByArtist;
};

// The tracks of sources that are switched on: drops remote tracks of the disabled source ids and local tracks inside a
// disabled folder. Run this before duplicateWinners so only enabled copies compete.
QVector<LocalTrack> enabledTracks(const QVector<LocalTrack> &tracks, const QStringList &disabledFolders, const QSet<QString> &disabledSources);
bool isInFolder(const QString &path, const QString &folder);

// Maps every row to its best directly matching copy, or itself.
QVector<int> duplicateWinners(const QVector<LocalTrack> &tracks);
