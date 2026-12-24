#pragma once

#include "sources.h"

#include <QThread>
#include <atomic>
#include <functional>

namespace TrackDownload {
enum Result { Saved, Cancelled, Collision, ReadFailed, WriteFailed, ConvertFailed };
using Read = std::function<qint64(qint64 offset, char *data, qint64 length)>;
using Progress = std::function<void(qint64 bytes, qint64 total)>;
Result save(const QString &destination, qint64 size, const Read &read, const Progress &progress,
            const std::atomic_bool &cancel);

// Stores a stream of unknown length. produce pushes chunks into write (false: the temporary file could not be written)
// and returns Saved once the stream ended completely, or the failure. The file is published, without replacing
// anything, only after produce returned Saved; every other outcome leaves nothing behind.
using Write = std::function<bool(const char *data, qint64 length)>;
using Produce = std::function<Result(const Write &write)>;
Result saveStream(const QString &destination, const Produce &produce, const std::atomic_bool &cancel);
}

class TrackDownloadThread : public QThread
{
    Q_OBJECT
public:
    // mp3Kbps > 0 (SFTP source only): the server converts the track to a CBR MP3 of that bitrate and the app saves
    // the stream instead of the original. durationSeconds (0 = unknown) only serves the progress estimate.
    TrackDownloadThread(const SftpSource &source, const QString &path, const QString &destination,
                        int mp3Kbps = 0, int durationSeconds = 0)
        : source(source), path(path), m_destination(destination), m_mp3Kbps(mp3Kbps), m_durationSeconds(durationSeconds) {}
    void cancel();
    const SftpSource source;
    const QString path;
    TrackDownload::Result result = TrackDownload::ReadFailed;

signals:
    void progress(double fraction);

protected:
    void run() override;

private:
    void runMp3(const std::function<void(qint64 bytes, qint64 total)> &report);
    const QString m_destination;
    const int m_mp3Kbps;
    const int m_durationSeconds;
    std::atomic_bool m_cancel{false};
    SshClient m_client;
    std::mutex m_connectionMutex;
    bool m_connected = false;
};
