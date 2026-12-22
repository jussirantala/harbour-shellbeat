#include "sftpscanner.h"
#include "sourceconnect.h"

#include "ffprobe.h"

#include <QCoreApplication>
#include <QSet>

namespace {
constexpr int maxFiles = 200000;
constexpr int maxDepth = 24;

QString joinPath(const QString &folder, const QString &name)
{
    if (folder.isEmpty()) return name;
    return folder.endsWith(QLatin1Char('/')) ? folder + name : folder + QLatin1Char('/') + name;
}

struct Listing {
    QVector<LocalTrack> files;
    bool complete = true;
};

Listing listMusic(SshClient &client, const QString &root, const ScanProgress &progress, const std::atomic_bool *cancel, QString *error)
{
    Listing listing;
    QVector<QPair<QString, int>> pending;
    pending.append(qMakePair(root, 0));
    int folders = 0;
    while (!pending.isEmpty()) {
        if (cancel && cancel->load()) { listing.complete = false; *error = QCoreApplication::translate("SftpScanner", "Cancelled"); break; }
        const auto current = pending.takeLast();
        QVector<SftpEntry> entries;
        QString folderError;
        if (!client.listDirectory(current.first, &entries, &folderError)) {
            listing.complete = false; // do not treat unreadable folders as deleted music
            if (current.first == root) *error = QCoreApplication::translate("SftpScanner", "Cannot list the music folder: %1").arg(folderError);
            continue;
        }
        progress(QCoreApplication::translate("SftpScanner", "Listing folders (%1), %2 music files").arg(++folders).arg(listing.files.size()));
        for (const SftpEntry &entry : entries) {
            const QString path = joinPath(current.first, entry.name);
            if (entry.isDir) {
                if (current.second < maxDepth) pending.append(qMakePair(path, current.second + 1));
                else listing.complete = false; // not looked into: its files must not be dropped from the cache
            } else if (isMusicFileName(entry.name)) {
                if (listing.files.size() >= maxFiles) { listing.complete = false; continue; }
                LocalTrack t;
                t.path = path;
                t.size = entry.size;
                t.mtime = entry.mtime;
                listing.files.append(t);
            }
        }
    }
    return listing;
}

SourceScanResult::Mode combine(bool server, bool sftp)
{
    if (server && sftp) return SourceScanResult::ModeMixed;
    if (server) return SourceScanResult::ModeServer;
    if (sftp) return SourceScanResult::ModeSftp;
    return SourceScanResult::ModeCached;
}
}

SourceScanResult scanSftpSource(const SftpSource &source, const SshTarget &target, const QString &trustedFingerprint,
                                TrackCache &cache, const ScanProgress &progress, const std::atomic_bool *cancel,
                                const QByteArray &probePrefix)
{
    SourceScanResult result;
    result.sourceId = source.id;
    const auto cancelled = [&] { return cancel && cancel->load(); };
    SshClient client;
    QString error;
    progress(QCoreApplication::translate("SftpScanner", "Connecting…"));
    SourceConnect::Info connectInfo;
    const SshClient::Status opened = SourceConnect::openSource(client, source, target, trustedFingerprint, &error, &connectInfo, cancel);
    switch (opened) {
    case SshClient::Ok: break;
    case SshClient::HostKeyUnknown:
        result.untrustedFingerprint = client.hostKeyFingerprint();
        result.error = SourceConnect::hostKeyProblemText(opened, connectInfo);
        return result;
    case SshClient::HostKeyMismatch:
        result.error = SourceConnect::hostKeyProblemText(opened, connectInfo);
        return result;
    default:
        result.error = cancelled() ? QCoreApplication::translate("SftpScanner", "Cancelled")
                                   : QCoreApplication::translate("SftpScanner", "Connection failed: %1").arg(error);
        return result;
    }
    if (!client.openSftp(&error)) { result.error = QCoreApplication::translate("SftpScanner", "Cannot open SFTP: %1").arg(error); return result; }

    Listing listing = listMusic(client, source.root, progress, cancel, &error);
    if (!error.isEmpty()) { result.error = error; return result; }
    result.filesFound = listing.files.size();

    const QHash<QString, LocalTrack> cached = cache.load(source.id);
    QVector<LocalTrack> known;     // unchanged, from the cache
    QVector<LocalTrack> todo;      // new or changed
    QSet<QString> listed;
    for (const LocalTrack &file : listing.files) {
        listed.insert(file.path);
        const auto it = cached.constFind(file.path);
        if (it != cached.constEnd() && it->size == file.size && it->mtime == file.mtime && it->hasAudioProperties && !it->needsMetadataRefresh)
            known.append(*it);
        else todo.append(file);
    }
    if (listing.complete) {
        QStringList gone;
        for (auto it = cached.constBegin(); it != cached.constEnd(); ++it) {
            if (!listed.contains(it.key())) gone.append(it.key());
        }
        if (!gone.isEmpty()) cache.remove(source.id, gone);
    }

    bool usedServer = false, usedSftp = false;
    QVector<LocalTrack> fresh;
    QHash<QString, LocalTrack> pendingByName; // path as sent to ffprobe -> file info
    for (const LocalTrack &t : todo) pendingByName.insert(t.path, t);

    if (source.scanMode == 0 && !todo.isEmpty()) {
        int check = -1;
        QString checkError;
        if (client.exec(ffprobeCheckCommand(probePrefix), QByteArray(), [](const QByteArray &) {}, &check, &checkError, cancel) && check == 0) {
            QStringList paths;
            for (const LocalTrack &t : todo) paths.append(t.path);
            QStringList sent;
            const QByteArray stdinData = encodeProbePaths(paths, &sent);
            QHash<QString, QString> sentToOriginal;
            for (int i = 0, j = 0; i < paths.size(); ++i) {
                const QString &p = paths.at(i);
                if (p.isEmpty() || p.contains(QChar(0)) || p.contains(QLatin1Char('\n'))) continue;
                sentToOriginal.insert(sent.at(j++), p);
            }
            QByteArray buffer;
            auto takeLine = [&](const QByteArray &line) {
                LocalTrack parsed;
                if (!parseProbeLine(line, &parsed)) return;
                const QString original = sentToOriginal.value(parsed.path);
                const auto it = pendingByName.find(original);
                if (original.isEmpty() || it == pendingByName.end()) return;
                parsed.path = original;
                parsed.sourceId = source.id;
                parsed.size = it->size;
                parsed.mtime = it->mtime;
                fresh.append(parsed);
                pendingByName.erase(it);
                if (fresh.size() % 25 == 0) progress(QCoreApplication::translate("SftpScanner", "Server scan: %1 of %2 files").arg(fresh.size()).arg(todo.size()));
            };
            int exitStatus = 0;
            QString execError;
            const bool ran = client.exec(ffprobeScanCommand(probePrefix), stdinData, [&](const QByteArray &chunk) {
                buffer += chunk;
                int newline;
                while ((newline = buffer.indexOf('\n')) >= 0) {
                    takeLine(buffer.left(newline));
                    buffer.remove(0, newline + 1);
                }
            }, &exitStatus, &execError, cancel);
            if (!buffer.isEmpty()) takeLine(buffer);
            usedServer = !fresh.isEmpty();
            if (!ran && !cancelled()) {
                // Transport failure: keep what completed and re-open the session for the fallback.
                client.close();
                if (cancelled()) { result.error = QCoreApplication::translate("SftpScanner", "Cancelled"); return result; }
                if (source.hasAlternative()) SourceConnect::AddressPreference::shared().transportFailed(source.id);
                const SshClient::Status again = SourceConnect::openSource(client, source, target, trustedFingerprint, &error, nullptr, cancel);
                if (again != SshClient::Ok || cancelled() || !client.openSftp(&error)) {
                    cache.store(source.id, fresh);
                    result.error = cancelled() ? QCoreApplication::translate("SftpScanner", "Cancelled")
                                               : QCoreApplication::translate("SftpScanner", "Connection lost during server scan");
                    result.tracks = known + fresh;
                    return result;
                }
            }
        }
    }

    if (!pendingByName.isEmpty() && !(cancel && cancel->load())) {
        QVector<LocalTrack> rest = pendingByName.values().toVector();
        int index = 0;
        for (const LocalTrack &file : rest) {
            if (cancel && cancel->load()) break;
            if (++index % 10 == 1) progress(QCoreApplication::translate("SftpScanner", "SFTP fallback: %1 of %2 files").arg(index).arg(rest.size()));
            SshClient::File remote;
            QString fileError;
            if (!client.openFile(file.path, &remote, &fileError)) { ++result.filesFailed; continue; }
            RemoteFileDevice device(&remote);
            LocalTrack track = readTrackFromDevice(device, file.path);
            result.tagBytesRead += device.bytesTransferred();
            track.sourceId = source.id;
            track.size = file.size;
            track.mtime = file.mtime;
            fresh.append(track);
            usedSftp = true;
        }
    }
    result.filesUpdated = fresh.size();
    if (!fresh.isEmpty()) cache.store(source.id, fresh);
    result.tracks = known + fresh;
    result.mode = combine(usedServer, usedSftp);
    if (cancel && cancel->load()) result.error = QCoreApplication::translate("SftpScanner", "Cancelled");
    result.complete = result.error.isEmpty();
    if (result.filesFailed && result.error.isEmpty())
        result.error = QCoreApplication::translate("SftpScanner", "%1 files could not be read").arg(result.filesFailed);
    return result;
}
