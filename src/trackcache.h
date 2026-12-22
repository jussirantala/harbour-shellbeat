#pragma once

#include "localmusic.h"

#include <QHash>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

// SQLite cache of scan results keyed by source id + path; local files use the empty source id. One instance per thread.
class TrackCache
{
public:
    // databasePath may be ":memory:" for tests.
    explicit TrackCache(const QString &databasePath);
    ~TrackCache();
    bool isOpen() const { return m_open; }
    QHash<QString, LocalTrack> load(const QString &sourceId) const;
    bool store(const QString &sourceId, const QVector<LocalTrack> &tracks);
    bool remove(const QString &sourceId, const QStringList &paths);
    bool removeSource(const QString &sourceId);

private:
    QString m_connection;
    bool m_open = false;
};
