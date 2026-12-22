#pragma once

#include "sources.h"

#include <QThread>
#include <atomic>
#include <functional>

namespace TrackDownload {
enum Result { Saved, Cancelled, Collision, ReadFailed, WriteFailed };
using Read = std::function<qint64(qint64 offset, char *data, qint64 length)>;
using Progress = std::function<void(qint64 bytes, qint64 total)>;
Result save(const QString &destination, qint64 size, const Read &read, const Progress &progress,
            const std::atomic_bool &cancel);
}

class TrackDownloadThread : public QThread
{
    Q_OBJECT
public:
    TrackDownloadThread(const SftpSource &source, const QString &path, const QString &destination)
        : source(source), path(path), m_destination(destination) {}
    void cancel();
    const SftpSource source;
    const QString path;
    TrackDownload::Result result = TrackDownload::ReadFailed;

signals:
    void progress(double fraction);

protected:
    void run() override;

private:
    const QString m_destination;
    std::atomic_bool m_cancel{false};
    SshClient m_client;
    std::mutex m_connectionMutex;
    bool m_connected = false;
};
