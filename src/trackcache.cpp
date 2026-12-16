#include "trackcache.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <atomic>

TrackCache::TrackCache(const QString &databasePath)
{
    static std::atomic<int> counter(0);
    m_connection = QStringLiteral("shellbeat-cache-%1").arg(counter.fetch_add(1));
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(databasePath);
    if (!db.open()) return;
    QSqlQuery query(db);
    m_open = query.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS tracks (source TEXT NOT NULL, path TEXT NOT NULL, size INTEGER, mtime INTEGER, "
        "title TEXT, artist TEXT, album TEXT, number INTEGER, duration INTEGER, PRIMARY KEY (source, path))"));
}

TrackCache::~TrackCache()
{
    { QSqlDatabase::database(m_connection, false).close(); }
    QSqlDatabase::removeDatabase(m_connection);
}

QHash<QString, LocalTrack> TrackCache::load(const QString &sourceId) const
{
    QHash<QString, LocalTrack> result;
    if (!m_open) return result;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    query.prepare(QStringLiteral("SELECT path, size, mtime, title, artist, album, number, duration FROM tracks WHERE source = ?"));
    query.addBindValue(sourceId);
    if (!query.exec()) return result;
    while (query.next()) {
        LocalTrack t;
        t.sourceId = sourceId;
        t.path = query.value(0).toString();
        t.size = query.value(1).toLongLong();
        t.mtime = query.value(2).toLongLong();
        t.title = query.value(3).toString();
        t.artist = query.value(4).toString();
        t.album = query.value(5).toString();
        t.number = query.value(6).toInt();
        t.durationSeconds = query.value(7).toInt();
        result.insert(t.path, t);
    }
    return result;
}

bool TrackCache::store(const QString &sourceId, const QVector<LocalTrack> &tracks)
{
    if (!m_open) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.transaction()) return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO tracks (source, path, size, mtime, title, artist, album, number, duration) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    for (const LocalTrack &t : tracks) {
        query.addBindValue(sourceId);
        query.addBindValue(t.path);
        query.addBindValue(t.size);
        query.addBindValue(t.mtime);
        query.addBindValue(t.title);
        query.addBindValue(t.artist);
        query.addBindValue(t.album);
        query.addBindValue(t.number);
        query.addBindValue(t.durationSeconds);
        if (!query.exec()) { db.rollback(); return false; }
    }
    return db.commit();
}

bool TrackCache::remove(const QString &sourceId, const QStringList &paths)
{
    if (!m_open) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.transaction()) return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM tracks WHERE source = ? AND path = ?"));
    for (const QString &path : paths) {
        query.addBindValue(sourceId);
        query.addBindValue(path);
        if (!query.exec()) { db.rollback(); return false; }
    }
    return db.commit();
}

bool TrackCache::removeSource(const QString &sourceId)
{
    if (!m_open) return false;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    query.prepare(QStringLiteral("DELETE FROM tracks WHERE source = ?"));
    query.addBindValue(sourceId);
    return query.exec();
}
