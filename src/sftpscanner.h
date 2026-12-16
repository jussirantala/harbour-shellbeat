#pragma once

#include "localmusic.h"
#include "sources.h"
#include "trackcache.h"

#include <atomic>
#include <functional>

struct SourceScanResult {
    enum Mode { ModeNone, ModeCached, ModeServer, ModeSftp, ModeMixed };
    QString sourceId;
    QVector<LocalTrack> tracks; // everything known for the source (cached + new)
    Mode mode = ModeNone;
    QString error;              // empty on success
    QString untrustedFingerprint; // set when the host key is not trusted yet
    int filesFound = 0;
    int filesUpdated = 0;       // read this scan (not served from the cache)
    int filesFailed = 0;
    qint64 tagBytesRead = 0;    // bytes transferred by SFTP partial reads
    bool complete = false;
};

using ScanProgress = std::function<void(const QString &text)>;

SourceScanResult scanSftpSource(const SftpSource &source, const SshTarget &target, const QString &trustedFingerprint,
                                TrackCache &cache, const ScanProgress &progress, const std::atomic_bool *cancel,
                                const QByteArray &probePrefix = QByteArray());
