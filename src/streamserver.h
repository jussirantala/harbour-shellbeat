#pragma once

#include "sources.h"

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
    };
    explicit StreamServer(QObject *parent = nullptr);
    ~StreamServer() override;
    bool start();
    // Registers a remote file and returns the URL to hand to the player (empty if the server is not running).
    QUrl urlFor(const QString &sourceId, const QString &remotePath);
    bool lookup(const QByteArray &token, int entry, Entry *out) const;

protected:
    void incomingConnection(qintptr handle) override;

private:
    QByteArray m_token;
    QList<QThread *> m_threads;
    mutable QMutex m_mutex;
    QHash<QString, int> m_ids; // sourceId + '\n' + path -> entry number
    QVector<Entry> m_entries;
};
