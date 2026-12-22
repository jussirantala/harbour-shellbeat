#include "playlists.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <atomic>

namespace {
constexpr int schemaVersion = 1;

// The playlists and the scan cache share library.sqlite. WAL lets a reader and the scan's writer work at the same time;
// a write transaction takes its lock when it starts (BEGIN IMMEDIATE) so it waits for the busy timeout instead of
// failing halfway.
void enableWal(QSqlQuery &query, const QString &path)
{
    if (path.isEmpty() || path == QLatin1String(":memory:")) return;
    query.exec(QStringLiteral("PRAGMA busy_timeout = 10000"));
    query.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    query.finish();
}
bool beginWrite(QSqlDatabase &database)
{
    QSqlQuery begin(database);
    return begin.exec(QStringLiteral("BEGIN IMMEDIATE"));
}
}

PlaylistStore::PlaylistStore(const QString &databasePath)
{
    static std::atomic<int> counter(0);
    m_connection = QStringLiteral("shellbeat-playlists-%1").arg(counter.fetch_add(1));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    database.setDatabaseName(databasePath);
    if (!database.open()) return;
    QSqlQuery query(database);
    enableWal(query, databasePath);
    // Existing databases only have the tracks table (user_version 0); the playlist tables are added without touching it.
    bool ok = query.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    ok = ok && query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS playlists (id INTEGER PRIMARY KEY AUTOINCREMENT, "
                                         "name TEXT NOT NULL, created INTEGER NOT NULL)"));
    ok = ok && query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS playlist_items (playlist INTEGER NOT NULL "
                                         "REFERENCES playlists(id) ON DELETE CASCADE, position INTEGER NOT NULL, "
                                         "source TEXT, path TEXT NOT NULL, title TEXT, artist TEXT, duration INTEGER, "
                                         "PRIMARY KEY (playlist, position))"));
    if (ok) {
        query.exec(QStringLiteral("PRAGMA user_version"));
        const int version = query.next() ? query.value(0).toInt() : 0;
        if (version < schemaVersion) ok = query.exec(QStringLiteral("PRAGMA user_version = %1").arg(schemaVersion));
    }
    m_open = ok;
}

PlaylistStore::~PlaylistStore()
{
    { QSqlDatabase::database(m_connection, false).close(); }
    QSqlDatabase::removeDatabase(m_connection);
}

QSqlDatabase PlaylistStore::db() const { return QSqlDatabase::database(m_connection, false); }

QVector<PlaylistInfo> PlaylistStore::playlists() const
{
    QVector<PlaylistInfo> result;
    if (!m_open) return result;
    QSqlQuery query(db());
    if (!query.exec(QStringLiteral("SELECT p.id, p.name, (SELECT COUNT(*) FROM playlist_items i WHERE i.playlist = p.id) "
                                   "FROM playlists p ORDER BY p.name COLLATE NOCASE, p.id")))
        return result;
    while (query.next()) {
        PlaylistInfo info;
        info.id = query.value(0).toLongLong();
        info.name = query.value(1).toString();
        info.count = query.value(2).toInt();
        result.append(info);
    }
    return result;
}

qint64 PlaylistStore::create(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (!m_open || trimmed.isEmpty()) return -1;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("INSERT INTO playlists (name, created) VALUES (?, ?)"));
    query.addBindValue(trimmed);
    query.addBindValue(qint64(QDateTime::currentDateTime().toTime_t()));
    return query.exec() ? query.lastInsertId().toLongLong() : -1;
}

bool PlaylistStore::rename(qint64 id, const QString &name)
{
    const QString trimmed = name.trimmed();
    if (!m_open || trimmed.isEmpty()) return false;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("UPDATE playlists SET name = ? WHERE id = ?"));
    query.addBindValue(trimmed);
    query.addBindValue(id);
    return query.exec() && query.numRowsAffected() == 1;
}

bool PlaylistStore::remove(qint64 id)
{
    if (!m_open) return false;
    QSqlDatabase database = db();
    if (!beginWrite(database)) return false;
    QSqlQuery query(database);
    query.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist = ?"));
    query.addBindValue(id);
    bool ok = query.exec();
    QSqlQuery second(database);
    second.prepare(QStringLiteral("DELETE FROM playlists WHERE id = ?"));
    second.addBindValue(id);
    ok = ok && second.exec() && second.numRowsAffected() == 1;
    if (!ok) { database.rollback(); return false; }
    return database.commit();
}

QString PlaylistStore::name(qint64 id) const
{
    if (!m_open) return {};
    QSqlQuery query(db());
    query.prepare(QStringLiteral("SELECT name FROM playlists WHERE id = ?"));
    query.addBindValue(id);
    return query.exec() && query.next() ? query.value(0).toString() : QString();
}

QVector<PlaylistEntry> PlaylistStore::entries(qint64 id) const
{
    QVector<PlaylistEntry> result;
    if (!m_open) return result;
    QSqlQuery query(db());
    query.prepare(QStringLiteral("SELECT source, path, title, artist, duration FROM playlist_items WHERE playlist = ? ORDER BY position"));
    query.addBindValue(id);
    if (!query.exec()) return result;
    while (query.next()) {
        PlaylistEntry e;
        e.ref = {query.value(0).toString(), query.value(1).toString(), query.value(2).toString(), query.value(3).toString()};
        e.durationSeconds = query.value(4).toInt();
        result.append(e);
    }
    return result;
}

bool PlaylistStore::append(qint64 id, const QVector<PlaylistEntry> &entries)
{
    if (!m_open || name(id).isEmpty()) return false;
    QSqlDatabase database = db();
    if (!beginWrite(database)) return false;
    QSqlQuery count(database);
    count.prepare(QStringLiteral("SELECT COUNT(*) FROM playlist_items WHERE playlist = ?"));
    count.addBindValue(id);
    int position = count.exec() && count.next() ? count.value(0).toInt() : 0;
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT INTO playlist_items (playlist, position, source, path, title, artist, duration) VALUES (?, ?, ?, ?, ?, ?, ?)"));
    for (const PlaylistEntry &e : entries) {
        query.addBindValue(id);
        query.addBindValue(position++);
        query.addBindValue(e.ref.sourceId);
        query.addBindValue(e.ref.path);
        query.addBindValue(e.ref.title);
        query.addBindValue(e.ref.artist);
        query.addBindValue(e.durationSeconds);
        if (!query.exec()) { database.rollback(); return false; }
    }
    return database.commit();
}

// Rewrites all positions of one playlist from an ordered list (simple and safe for the sizes involved).
static bool rewrite(QSqlDatabase database, qint64 id, const QVector<PlaylistEntry> &entries)
{
    if (!beginWrite(database)) return false;
    QSqlQuery clear(database);
    clear.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist = ?"));
    clear.addBindValue(id);
    if (!clear.exec()) { database.rollback(); return false; }
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT INTO playlist_items (playlist, position, source, path, title, artist, duration) VALUES (?, ?, ?, ?, ?, ?, ?)"));
    int position = 0;
    for (const PlaylistEntry &e : entries) {
        query.addBindValue(id);
        query.addBindValue(position++);
        query.addBindValue(e.ref.sourceId);
        query.addBindValue(e.ref.path);
        query.addBindValue(e.ref.title);
        query.addBindValue(e.ref.artist);
        query.addBindValue(e.durationSeconds);
        if (!query.exec()) { database.rollback(); return false; }
    }
    return database.commit();
}

bool PlaylistStore::removeAt(qint64 id, int position)
{
    QVector<PlaylistEntry> list = entries(id);
    if (!m_open || position < 0 || position >= list.size()) return false;
    list.remove(position);
    return rewrite(db(), id, list);
}

bool PlaylistStore::move(qint64 id, int from, int to)
{
    QVector<PlaylistEntry> list = entries(id);
    if (!m_open || from < 0 || from >= list.size() || to < 0 || to >= list.size()) return false;
    if (from == to) return true;
    const PlaylistEntry entry = list.at(from);
    list.remove(from);
    list.insert(to, entry);
    return rewrite(db(), id, list);
}
