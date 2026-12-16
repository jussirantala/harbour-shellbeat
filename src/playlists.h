#pragma once

#include "queuestate.h"

#include <QSqlDatabase>
#include <QString>
#include <QVector>

struct PlaylistInfo {
    qint64 id = 0;
    QString name;
    int count = 0;
};

struct PlaylistEntry {
    TrackRef ref;
    int durationSeconds = 0; // snapshot, used when the track is not in the library
};

// Playlists in the library SQLite file (tables playlists and playlist_items next to the track cache).
// Entries reference tracks by source id + path, so local and SFTP tracks can be mixed and an entry can outlive its
// track. Positions are kept contiguous (0..n-1). One instance per thread.
class PlaylistStore
{
public:
    // databasePath may be ":memory:" for tests. Creates or upgrades the schema (PRAGMA user_version).
    explicit PlaylistStore(const QString &databasePath);
    ~PlaylistStore();
    bool isOpen() const { return m_open; }

    QVector<PlaylistInfo> playlists() const;
    // Returns the new id or -1. An empty (after trimming) name is refused.
    qint64 create(const QString &name);
    bool rename(qint64 id, const QString &name);
    bool remove(qint64 id);
    QString name(qint64 id) const;

    QVector<PlaylistEntry> entries(qint64 id) const;
    bool append(qint64 id, const QVector<PlaylistEntry> &entries);
    bool removeAt(qint64 id, int position);
    // Moves the entry at `from` so that it ends up at index `to`.
    bool move(qint64 id, int from, int to);

private:
    QSqlDatabase db() const;
    QString m_connection;
    bool m_open = false;
};
