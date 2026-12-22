#include "trackcache.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlError>
#include <QSet>
#include <QSqlQuery>
#include <QVariant>
#include <algorithm>
#include <atomic>
#include <limits>

namespace {
// See playlists.cpp: shared database file, WAL and write transactions that take their lock at the start.
void enableWal(QSqlQuery &query, const QString &path)
{
    if (path.isEmpty() || path == QLatin1String(":memory:")) return;
    query.exec(QStringLiteral("PRAGMA busy_timeout = 10000"));
    query.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    query.finish();
}
bool beginWrite(QSqlDatabase &db)
{
    QSqlQuery begin(db);
    return begin.exec(QStringLiteral("BEGIN IMMEDIATE"));
}

// artist ids, album artist ids and release id, separated by tabs (ids hold no tab or space)
QString mbidsText(const LocalTrack &t)
{
    return t.artistMbids.join(QLatin1Char(' ')) + QLatin1Char('\t') + t.albumArtistMbids.join(QLatin1Char(' ')) + QLatin1Char('\t') + t.releaseMbid;
}

void readMbidsText(const QString &text, LocalTrack &t)
{
    const QStringList parts = text.split(QLatin1Char('\t'));
    t.artistMbids = parts.value(0).split(QLatin1Char(' '), QString::SkipEmptyParts);
    t.albumArtistMbids = parts.value(1).split(QLatin1Char(' '), QString::SkipEmptyParts);
    t.releaseMbid = parts.value(2).trimmed();
}

// The separate names of a multi-valued artist and album artist tag as JSON, or an empty text when both are single names.
QString creditValuesText(const LocalTrack &t)
{
    if (t.artistValues.isEmpty() && t.albumArtistValues.isEmpty()) return QStringLiteral("");
    return QString::fromUtf8(QJsonDocument(QJsonArray{QJsonArray::fromStringList(t.artistValues),
                                                      QJsonArray::fromStringList(t.albumArtistValues)}).toJson(QJsonDocument::Compact));
}

void readCreditValues(const QString &text, LocalTrack &t)
{
    if (text.isEmpty()) return;
    const QJsonArray lists = QJsonDocument::fromJson(text.toUtf8()).array();
    for (const QJsonValue &value : lists.at(0).toArray()) t.artistValues.append(value.toString());
    for (const QJsonValue &value : lists.at(1).toArray()) t.albumArtistValues.append(value.toString());
}

// Local files use the empty source id; a null QString would be bound as NULL, which the column rejects.
QString boundSource(const QString &sourceId) { return sourceId.isNull() ? QStringLiteral("") : sourceId; }
}

TrackCache::TrackCache(const QString &databasePath)
{
    static std::atomic<int> counter(0);
    m_connection = QStringLiteral("shellbeat-cache-%1").arg(counter.fetch_add(1));
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(databasePath);
    if (!db.open()) return;
    QSqlQuery query(db);
    enableWal(query, databasePath);
    const auto readColumns = [&](QSet<QString> *columns) {
        columns->clear();
        if (!query.exec(QStringLiteral("PRAGMA table_info(tracks)"))) return false;
        while (query.next()) columns->insert(query.value(1).toString());
        query.finish();
        return true;
    };
    const QList<QPair<QString, QString>> migrations = {
        {QStringLiteral("bitrate"), QStringLiteral("INTEGER")},
        {QStringLiteral("sampleRate"), QStringLiteral("INTEGER")},
        {QStringLiteral("lossless"), QStringLiteral("INTEGER")},
        {QStringLiteral("year"), QStringLiteral("INTEGER")},
        {QStringLiteral("albumArtist"), QStringLiteral("TEXT")},
        {QStringLiteral("indexedDurationMs"), QStringLiteral("INTEGER")},
        // MusicBrainz ids: NULL until the file has been read for them, which makes the next scan read it again once.
        {QStringLiteral("mbids"), QStringLiteral("TEXT")},
        {QStringLiteral("creditValues"), QStringLiteral("TEXT")}
    };
    QSet<QString> columns;
    if (!readColumns(&columns)) return;
    if (std::all_of(migrations.cbegin(), migrations.cend(), [&](const QPair<QString, QString> &column) {
        return columns.contains(column.first);
    })) {
        m_open = true;
        return;
    }
    if (!beginWrite(db)) return;
    // Another opener may have finished the migration while this connection waited for the write lock.
    if (!readColumns(&columns)) { db.rollback(); return; }
    if (columns.isEmpty() && !query.exec(QStringLiteral(
        "CREATE TABLE tracks (source TEXT NOT NULL, path TEXT NOT NULL, size INTEGER, mtime INTEGER, "
        "title TEXT, artist TEXT, album TEXT, number INTEGER, duration INTEGER, PRIMARY KEY (source, path))"))) {
        db.rollback();
        return;
    }
    for (const auto &column : migrations) {
        if (!columns.contains(column.first) && !query.exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN %1 %2")
                                                           .arg(column.first, column.second))) {
            db.rollback();
            return;
        }
    }
    m_open = db.commit();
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
    query.prepare(QStringLiteral("SELECT path, size, mtime, title, artist, album, number, duration, bitrate, sampleRate, lossless, year, albumArtist, indexedDurationMs, mbids, creditValues FROM tracks WHERE source = ?"));
    query.addBindValue(boundSource(sourceId));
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
        t.bitrate = query.value(8).toInt();
        t.sampleRate = query.value(9).toInt();
        t.lossless = query.value(10).toBool();
        t.year = query.value(11).toInt();
        t.albumArtist = query.value(12).toString();
        t.indexedDurationMs = query.value(13).toInt();
        t.needsMetadataRefresh = query.isNull(11) || query.isNull(12) || query.isNull(14);
        readMbidsText(query.value(14).toString(), t);
        readCreditValues(query.value(15).toString(), t);
        t.hasAudioProperties = !query.isNull(8);
        if (!t.hasAudioProperties && t.durationSeconds > 0 && t.size > 0)
            t.bitrate = int(qMin<double>(std::numeric_limits<int>::max(), double(t.size) * 8 / t.durationSeconds));
        result.insert(t.path, t);
    }
    return result;
}

bool TrackCache::store(const QString &sourceId, const QVector<LocalTrack> &tracks)
{
    if (!m_open) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginWrite(db)) return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO tracks (source, path, size, mtime, title, artist, album, number, duration, bitrate, sampleRate, lossless, year, albumArtist, indexedDurationMs, mbids, creditValues) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    for (const LocalTrack &t : tracks) {
        query.addBindValue(boundSource(sourceId));
        query.addBindValue(t.path);
        query.addBindValue(t.size);
        query.addBindValue(t.mtime);
        query.addBindValue(t.title);
        query.addBindValue(t.artist);
        query.addBindValue(t.album);
        query.addBindValue(t.number);
        query.addBindValue(t.durationSeconds);
        query.addBindValue(t.hasAudioProperties ? QVariant(t.bitrate) : QVariant());
        query.addBindValue(t.sampleRate);
        query.addBindValue(t.lossless);
        query.addBindValue(t.year);
        query.addBindValue(t.albumArtist.isEmpty() ? QStringLiteral("") : t.albumArtist);
        query.addBindValue(t.indexedDurationMs);
        query.addBindValue(mbidsText(t));
        query.addBindValue(creditValuesText(t));
        if (!query.exec()) { db.rollback(); return false; }
    }
    return db.commit();
}

bool TrackCache::remove(const QString &sourceId, const QStringList &paths)
{
    if (!m_open) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginWrite(db)) return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM tracks WHERE source = ? AND path = ?"));
    for (const QString &path : paths) {
        query.addBindValue(boundSource(sourceId));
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
    query.addBindValue(boundSource(sourceId));
    return query.exec();
}
