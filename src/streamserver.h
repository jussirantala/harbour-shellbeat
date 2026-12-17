#pragma once

#include "sources.h"
#include "streamcache.h"

#include <QHash>
#include <QMutex>
#include <QTcpServer>
#include <QThread>
#include <QUrl>

// Loopback-only HTTP server that maps Range requests to SFTP reads, so that Qt Multimedia can play and seek
// remote files. Listens on 127.0.0.1 with a random port; every URL carries a random per-session token.
// Each connection runs on its own thread with its own SSH session and is torn down when the client disconnects.
class StreamServer : public QTcpServer
{
    Q_OBJECT
public:
    struct Entry {
        QString sourceId;
        QString path;
        int kbps; // > 0: stream a server-side Ogg Opus transcode at this bitrate instead of the file
        qint64 bytesPerSecond; // audio data rate estimate for the buffering reserve, 0 if unknown
    };
    explicit StreamServer(QObject *parent = nullptr);
    ~StreamServer() override;
    bool start();
    // Registers a remote file and returns the URL to hand to the player (empty if the server is not running).
    // With kbps > 0 the URL streams an Ogg Opus transcode made by the server (see transcode.h) that starts at startSeconds;
    // such a stream is not seekable, the player restarts it at another start instead.
    // bytesPerSecond is the estimated data rate of what the player receives; it sizes the buffering reserve.
    QUrl urlFor(const QString &sourceId, const QString &remotePath, int kbps = 0, double startSeconds = 0, qint64 bytesPerSecond = 0);
    bool lookup(const QByteArray &token, int entry, Entry *out) const;
    // Read-ahead cache shared by the connection threads.
    StreamCache &cache() { return m_cache; }
    StreamCache::BufferState bufferState() const { return m_cache.bufferState(); }

protected:
    void incomingConnection(qintptr handle) override;

private:
    QByteArray m_token;
    StreamCache m_cache;
    QList<QThread *> m_threads;
    mutable QMutex m_mutex;
    QHash<QString, int> m_ids; // sourceId + '\n' + path + '\n' + kbps -> entry number
    QVector<Entry> m_entries;
};
