#include "library.h"
#include "sourceconnect.h"

#include <QJsonDocument>
#include <QJsonObject>

#include "coverprovider.h"
#include "ffprobe.h"
#include "grouping.h"
#include "m3u.h"
#include "mp4boxes.h"
#include "transcode.h"
#include "trackdownload.h"

#include <QDateTime>
#include <QFile>
#include <QElapsedTimer>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <random>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QStorageInfo>

namespace {
QString cacheFilePath() { return QDir(SourceStore::dataDirectory()).filePath(QStringLiteral("library.sqlite")); }

QString modeLabel(int mode)
{
    switch (mode) {
    case SourceScanResult::ModeServer: return Library::tr("Server scan (ffprobe)");
    case SourceScanResult::ModeSftp: return Library::tr("SFTP fallback (partial reads)");
    case SourceScanResult::ModeMixed: return Library::tr("Server scan + SFTP fallback");
    case SourceScanResult::ModeCached: return Library::tr("No changes since last scan");
    default: return QString();
    }
}
QVector<LocalTrack> cachedTracks(TrackCache &cache, const QVector<SftpSource> &sources)
{
    QVector<LocalTrack> tracks;
    for (const SftpSource &source : sources) {
        const auto cached = cache.load(source.id);
        for (auto it = cached.cbegin(); it != cached.cend(); ++it) tracks.append(it.value());
    }
    return tracks;
}

QSet<QString> disabledSourceIds(const QVector<SftpSource> &sources)
{
    QSet<QString> ids;
    for (const SftpSource &source : sources) {
        if (!source.enabled) ids.insert(source.id);
    }
    return ids;
}

QVariantList artistSummaries(const LocalScan &scan, const AlbumIndex &index, const QString &needle,
                             const QVariantList &unfiltered = {});
QVariantMap albumSummary(const LocalScan &scan, const AlbumIndex &index, const QVector<int> &rows, const QString &key);

struct LibraryIndex {
    LocalScan scan;
    int enabledTrackCount = 0;
    AlbumIndex albumIndex;
    QVariantList artists;
    QVariantList albums;
    QHash<QString, int> rowByRef;
};

LibraryIndex buildIndex(const LocalScan &local, const QVector<LocalTrack> &remote, const QStringList &disabledFolders,
                        const QSet<QString> &disabledSources, bool hideDuplicates)
{
    LibraryIndex result;
    const QVector<LocalTrack> all = enabledTracks(local.tracks + remote, disabledFolders, disabledSources);
    result.enabledTrackCount = all.size();
    const QVector<int> winners = hideDuplicates ? duplicateWinners(all) : QVector<int>();
    result.scan.unavailableFolders = local.unavailableFolders;
    result.scan.tracks.reserve(all.size());
    result.rowByRef.reserve(all.size());
    QVector<int> visibleRows(all.size(), -1);
    for (int i = 0; i < all.size(); ++i) {
        if (!winners.isEmpty() && winners.at(i) != i) continue;
        visibleRows[i] = result.scan.tracks.size();
        result.scan.tracks.append(all.at(i));
    }
    for (int i = 0; i < all.size(); ++i) {
        const LocalTrack &t = all.at(i);
        result.rowByRef.insert(t.sourceId + QLatin1Char('\x1f') + t.path, visibleRows.at(winners.value(i, i)));
    }
    result.albumIndex.rebuild(result.scan);
    result.artists = artistSummaries(result.scan, result.albumIndex, QString());
    for (const QString &key : result.albumIndex.keys())
        result.albums.append(albumSummary(result.scan, result.albumIndex, result.albumIndex.rows(key), key));
    return result;
}
}

class LibraryIndexThread : public QThread
{
public:
    LibraryIndexThread(const LocalScan &local, const QVector<LocalTrack> &remote, const QStringList &disabledFolders,
                       const QSet<QString> &disabledSources, bool hideDuplicates)
        : m_local(local), m_remote(remote), m_disabledFolders(disabledFolders),
          m_disabledSources(disabledSources), m_hideDuplicates(hideDuplicates) {}

    LibraryIndex result;

protected:
    void run() override { result = buildIndex(m_local, m_remote, m_disabledFolders, m_disabledSources, m_hideDuplicates); }

private:
    const LocalScan m_local;
    const QVector<LocalTrack> m_remote;
    const QStringList m_disabledFolders;
    const QSet<QString> m_disabledSources;
    const bool m_hideDuplicates;
};

namespace {
// Bump when the local tag reading changes in a way that makes cached local rows wrong.
constexpr int localCacheVersion = 1;
const QString localCacheVersionKey = QStringLiteral("localCacheVersion");
}

void ScanThread::readLocalFolders(TrackCache &cache)
{
    QHash<QString, LocalTrack> cachedLocal; // also read when not reusable, to forget rows of files that are gone
    if (cache.isOpen()) cachedLocal = cache.load(QString());
    local = scanLocalMusic(m_folders, &m_cancel, m_useLocalCache ? &cachedLocal : nullptr);
    if (!m_cancel && cache.isOpen()) {
        // Remember what was read, and forget files that are gone or that no configured folder contains any more.
        // Rows of folders that are off or unavailable stay.
        QVector<LocalTrack> changed;
        QSet<QString> found;
        for (const LocalTrack &t : local.tracks) {
            found.insert(t.path);
            const auto known = cachedLocal.constFind(t.path);
            if (!m_useLocalCache || known == cachedLocal.constEnd() || !cachedTrackIsCurrent(known.value(), t.size, t.mtime)) changed.append(t);
        }
        QStringList stale;
        for (auto it = cachedLocal.cbegin(); it != cachedLocal.cend(); ++it) {
            const auto contains = [&](const QString &folder) { return isInFolder(it.key(), folder); };
            const bool configured = std::any_of(m_configuredFolders.cbegin(), m_configuredFolders.cend(), contains);
            const bool scanned = std::any_of(m_folders.cbegin(), m_folders.cend(), contains);
            if (!configured || (scanned && !found.contains(it.key()))) stale.append(it.key());
        }
        if (!changed.isEmpty()) cache.store(QString(), changed);
        if (!stale.isEmpty()) cache.remove(QString(), stale);
    }
    // Keep tracks from folders intentionally skipped because they were disabled at scan start.
    if (!m_disabledFolders.isEmpty()) {
        for (const LocalTrack &t : m_previousLocal.tracks) {
            const auto contains = [&](const QString &folder) { return isInFolder(t.path, folder); };
            if (std::any_of(m_disabledFolders.cbegin(), m_disabledFolders.cend(), contains)
                    && std::none_of(m_folders.cbegin(), m_folders.cend(), contains))
                local.tracks.append(t);
        }
    }
}

void ScanThread::run()
{
    TrackCache cache(m_cachePath);
    if (m_readLocal) readLocalFolders(cache);
    else local = m_previousLocal;
    if (m_sources.isEmpty() || m_cancel) return;
    for (const SftpSource &source : m_servers) {
        if (m_cancel) return;
        if (!SourceStore::isSourceEnabled(source.id)) continue;
        QElapsedTimer progressTimer;
        const QString id = source.id;
        const auto result = scanSftpSource(source, SourceStore::targetFor(source),
                                     SourceStore::trustedFingerprint(source.host, source.port), cache,
                                     [this, &id, &progressTimer](const QString &text) {
            if (!progressTimer.isValid() || progressTimer.elapsed() >= 200) {
                progressTimer.start();
                emit sourceProgress(id, text);
            }
        }, &m_cancel);
        remote.append({id, result.error, result.mode, result.tracks.size(), result.tagBytesRead,
                       result.complete || result.mode != SourceScanResult::ModeNone || result.error.isEmpty()});
    }
    // Reload persisted rows after pruning/writing, including cached rows from incomplete or disabled sources.
    if (!m_cancel) cachedRemote = cachedTracks(cache, m_sources);
}

void Library::requestLyrics(const QString &source, const QString &path)
{
    const int row = rowFor(source, path);
    auto answer = [this, source, path](const QVariantMap &map) { emit lyricsReady(source, path, map); };
    if (row < 0) { answer(QVariantMap{{QStringLiteral("found"), false}}); return; }
    const LocalTrack &t = m_scan.tracks.at(row);
    auto *thread = new LyricsThread({t.sourceId, t.path, t.title, t.artist, 0}, t.album, t.durationSeconds, onlineLyrics());
    m_lyricsThreads.append(thread);
    connect(thread, &QThread::finished, this, [this, thread, answer] {
        QVariantList lines;
        for (const LyricLine &line : thread->result.lines)
            lines.append(QVariantMap{{QStringLiteral("t"), double(line.timeMs)}, {QStringLiteral("text"), line.text}});
        answer(QVariantMap{{QStringLiteral("found"), !thread->result.isEmpty()}, {QStringLiteral("synced"), thread->result.synced},
                           {QStringLiteral("origin"), thread->origin}, {QStringLiteral("sidecarExtension"), thread->sidecarExtension},
                           {QStringLiteral("lines"), lines},
                           {QStringLiteral("plain"), thread->result.plain}, {QStringLiteral("askedOnline"), thread->askedOnline}});
        m_lyricsThreads.removeOne(thread);
        thread->deleteLater();
    });
    thread->start();
}

void ConnectionTestThread::run()
{
    testMain();
    if (m_source.hasAlternative() && !m_cancel) testAlternative();
}

void ConnectionTestThread::testAlternative()
{
    alternativeTested = true;
    mainFingerprint = SourceStore::trustedFingerprint(m_source.host, m_source.port);
    if (mainFingerprint.isEmpty()) {
        // The alternative is only ever used with the key pinned for the main address.
        alternativeMessage = Library::tr("Trust the host key of the main address first. The alternative address is only used when it presents the same key.");
        return;
    }
    SshTarget target = m_target;
    target.host = m_source.altHost;
    target.port = m_source.alternativePort();
    target.connectTimeoutMs = 3000;
    SshClient client;
    QString error;
    switch (client.open(target, mainFingerprint, &error)) {
    case SshClient::Ok: break;
    case SshClient::HostKeyMismatch:
        alternativeMismatch = true;
        alternativeFingerprint = client.hostKeyFingerprint();
        alternativeMessage = Library::tr("WARNING: the alternative address (%1) presents a different host key than the main address. It will not be used.")
                                 .arg(SourceStore::formatAddress(m_source.altHost, m_source.alternativePort()));
        return;
    default:
        alternativeMessage = error;
        return;
    }
    if (!client.openSftp(&error)) { alternativeMessage = error; return; }
    SftpEntry root;
    if (!client.statFile(m_source.root, &root, &error) || !root.isDir) {
        alternativeMessage = Library::tr("Connected, but the music folder was not found.");
        return;
    }
    alternativeOk = true;
    alternativeMessage = Library::tr("Connected. Music folder found.");
}

void ConnectionTestThread::testMain()
{
    SshClient client;
    QString error;
    switch (client.open(m_target, SourceStore::trustedFingerprint(m_source.host, m_source.port), &error)) {
    case SshClient::Ok: break;
    case SshClient::HostKeyUnknown:
        needsTrust = true;
        fingerprint = client.hostKeyFingerprint();
        message = Library::tr("The server's host key is not known yet.");
        return;
    case SshClient::HostKeyMismatch:
        changedKey = true;
        fingerprint = client.hostKeyFingerprint();
        message = Library::tr("WARNING: the host key of this server has CHANGED. Someone may be intercepting the connection. Nothing was sent.");
        return;
    default:
        message = error;
        return;
    }
    if (!client.openSftp(&error)) { message = error; return; }
    SftpEntry root;
    if (!client.statFile(m_source.root, &root, &error) || !root.isDir) {
        message = Library::tr("Connected, but the music folder was not found.");
        return;
    }
    int status = -1;
    QString execError;
    const bool shell = client.exec(ffprobeCheckCommand(), QByteArray(), [](const QByteArray &) {}, &status, &execError, &m_cancel);
    ok = true;
    message = Library::tr("Connected. Music folder found. Server scan: %1.")
                  .arg(shell && status == 0 ? Library::tr("ffprobe available") : Library::tr("not available, SFTP fallback will be used"));
}

Library::Library(QObject *parent)
    : QObject(parent),
      m_folders(m_settings.value(QStringLiteral("localFolders")).toStringList()),
      m_disabledFolders(SourceStore::disabledFolders()),
      m_sources(SourceStore::loadSources())
{
    SourceStore::removeOrphanKeys();
    new SourceConnect::NetworkWatcher(this); // a network change makes the next connection try both addresses again
    connect(&SourceConnect::AddressPreference::shared(), &SourceConnect::AddressPreference::selectionChanged,
            this, &Library::sourceAddressChanged, Qt::QueuedConnection);
    connect(&SourceConnect::AddressPreference::shared(), &SourceConnect::AddressPreference::warningChanged,
            this, &Library::sourcesChanged, Qt::QueuedConnection);
    m_stream.start();
    m_localCacheValid = m_settings.value(localCacheVersionKey, 0).toInt() == localCacheVersion;
    loadCachedLocalTracks();
    loadCachedRemoteTracks();
    mergeScan();
    // The cached index is shown right away and only the local folders are read in the background; that scan also
    // refreshes old local rows (NULL MusicBrainz ids) and publishes the local library without waiting for any server.
    // Servers are never contacted at launch. Their old rows are re-read by the next scan the user starts.
    if (!m_folders.isEmpty()) startScan(true, false);
}

Library::~Library()
{
    // Ask every worker to stop and give them one shared deadline. A thread that is still inside a blocking network call
    // is left running (and leaked) rather than terminated; the process ends right after.
    if (m_download) m_download->cancel();
    if (m_worker) m_worker->cancel();
    if (m_test) m_test->cancel();
    for (EncoderCheckThread *thread : m_encoderThreads) thread->cancel();
    for (LyricsThread *thread : m_lyricsThreads) thread->requestInterruption();
    QElapsedTimer deadline;
    deadline.start();
    constexpr int shutdownMs = 5000;
    const auto finish = [&](QThread *thread) {
        if (thread->wait(int(qMax<qint64>(0, shutdownMs - deadline.elapsed())))) delete thread;
    };
    if (m_download) finish(m_download);
    if (m_worker) finish(m_worker);
    if (m_indexWorker) finish(m_indexWorker);
    if (m_test) finish(m_test);
    for (LyricsThread *thread : m_lyricsThreads) finish(thread);
    for (EncoderCheckThread *thread : m_encoderThreads) finish(thread);
}

void Library::loadCachedRemoteTracks()
{
    if (m_sources.isEmpty()) { m_remoteTracks.clear(); return; }
    TrackCache cache(cacheFilePath());
    m_remoteTracks = cachedTracks(cache, m_sources);
}

// Local tracks of the folders that can be read now; a folder that is gone (an SD card) shows nothing until it returns.
void Library::loadCachedLocalTracks()
{
    m_localScan = LocalScan();
    if (m_folders.isEmpty() || !m_localCacheValid) return;
    QStringList available;
    for (const QString &folder : m_folders) {
        if (allowedFolder(folder) == folder) available.append(folder);
    }
    if (available.isEmpty()) return;
    TrackCache cache(cacheFilePath());
    const auto cached = cache.load(QString());
    for (auto it = cached.cbegin(); it != cached.cend(); ++it) {
        const auto contains = [&](const QString &folder) { return isInFolder(it.key(), folder); };
        if (std::any_of(available.cbegin(), available.cend(), contains)) m_localScan.tracks.append(it.value());
    }
    std::sort(m_localScan.tracks.begin(), m_localScan.tracks.end(), [](const LocalTrack &a, const LocalTrack &b) { return a.path < b.path; });
}

void Library::mergeScan()
{
    LibraryIndex index = buildIndex(m_localScan, m_remoteTracks, m_disabledFolders, disabledSourceIds(m_sources), hideDuplicates());
    m_enabledTrackCount = index.enabledTrackCount;
    m_scan = std::move(index.scan);
    m_albumIndex = std::move(index.albumIndex);
    m_rowByRef = std::move(index.rowByRef);
    m_artists = std::move(index.artists);
    m_albums = std::move(index.albums);
}

void Library::updateIndex()
{
    ++m_indexRevision;
    if (scanning()) {
        if (!m_indexWorker) startIndex();
    } else {
        mergeScan();
        emit libraryChanged();
        emit scanChanged();
    }
}

void Library::startIndex()
{
    const quint64 revision = m_indexRevision;
    auto *worker = new LibraryIndexThread(m_localScan, m_remoteTracks, m_disabledFolders, disabledSourceIds(m_sources), hideDuplicates());
    m_indexWorker = worker;
    connect(worker, &QThread::finished, this, [this, worker, revision] {
        m_indexWorker = nullptr;
        worker->deleteLater();
        if (revision != m_indexRevision) { startIndex(); return; }
        m_enabledTrackCount = worker->result.enabledTrackCount;
        m_scan = std::move(worker->result.scan);
        m_albumIndex = std::move(worker->result.albumIndex);
        m_rowByRef = std::move(worker->result.rowByRef);
        m_artists = std::move(worker->result.artists);
        m_albums = std::move(worker->result.albums);
        if (m_finishingScan) {
            m_progress.clear();
            m_scanningSources.clear();
        }
        m_finishingScan = false;
        emit libraryChanged();
        emit scanChanged();
        emit sourcesChanged();
        applyPendingRemovals();
    });
    worker->start();
}

void Library::applyPendingRemovals()
{
    if (scanning()) return;
    const QStringList folders = m_pendingFolderRemovals;
    const QStringList sources = m_pendingSourceRemovals;
    m_pendingFolderRemovals.clear();
    m_pendingSourceRemovals.clear();
    for (const QString &id : sources) removeSftpSource(id);
    for (const QString &path : folders) removeFolder(path);
}

QStringList Library::allowedRoots() const
{
    QStringList roots;
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (!music.isEmpty()) roots.append(music);
    for (const auto &volume : QStorageInfo::mountedVolumes()) {
        if (volume.isReady() && volume.rootPath().startsWith(QStringLiteral("/run/media/")))
            roots.append(volume.rootPath());
    }
    roots.removeDuplicates();
    return roots;
}

QString Library::allowedFolder(const QString &path) const
{
    if (path.isEmpty()) return {};
    const QFileInfo dir(path);
    if (!dir.isDir() || !dir.isReadable()) return {};
    const QString canonical = dir.canonicalFilePath();
    if (canonical.isEmpty()) return {};
    for (const auto &root : allowedRoots()) {
        const QString base = QDir::cleanPath(root);
        if (canonical == base || canonical.startsWith(base + QLatin1Char('/'))) return canonical;
    }
    return {};
}

QVariantList Library::subfolders(const QString &path) const
{
    QVariantList result;
    auto append = [&](const QString &folder, const QString &name) {
        result.append(QVariantMap{{QStringLiteral("path"), folder}, {QStringLiteral("name"), name}});
    };
    if (path.isEmpty()) {
        const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
        for (const auto &root : allowedRoots()) {
            if (!allowedFolder(root).isEmpty()) append(root, root == music ? tr("Music") : QFileInfo(root).fileName());
        }
    } else {
        const QString folder = allowedFolder(path);
        if (!folder.isEmpty()) {
            for (const auto &entry : QDir(folder).entryInfoList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::IgnoreCase))
                append(entry.absoluteFilePath(), entry.fileName());
        }
    }
    return result;
}

QStringList Library::downloadRoots() const
{
    QStringList roots = allowedRoots();
    for (auto location : {QStandardPaths::DownloadLocation, QStandardPaths::DocumentsLocation}) {
        const QString root = QStandardPaths::writableLocation(location);
        if (!root.isEmpty()) roots.append(root);
    }
    roots.removeDuplicates();
    return roots;
}

namespace {
QString allowedDownloadFolder(const QString &path, const QStringList &roots)
{
    if (path.isEmpty()) return {};
    const QFileInfo dir(path);
    if (!dir.isDir() || !dir.isReadable()) return {};
    const QString canonical = dir.canonicalFilePath();
    for (const QString &root : roots) {
        if (canonical == root || isInFolder(canonical, root)) return canonical;
    }
    return {};
}
}

QVariantList Library::downloadFolders(const QString &path) const
{
    const QStringList roots = downloadRoots();
    QVariantList result;
    const auto append = [&](const QString &folder, const QString &name) {
        result.append(QVariantMap{{QStringLiteral("path"), folder}, {QStringLiteral("name"), name},
                                  {QStringLiteral("writable"), QFileInfo(folder).isWritable()}});
    };
    if (path.isEmpty()) {
        for (const QString &root : roots) {
            if (allowedDownloadFolder(root, roots).isEmpty()) continue;
            QString label = QFileInfo(root).fileName();
            if (root == QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)) label = tr("Downloads");
            else if (root == QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)) label = tr("Documents");
            else if (root == QStandardPaths::writableLocation(QStandardPaths::MusicLocation)) label = tr("Music");
            append(root, label);
        }
    } else {
        const QString folder = allowedDownloadFolder(path, roots);
        if (!folder.isEmpty()) {
            for (const auto &entry : QDir(folder).entryInfoList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::IgnoreCase))
                append(entry.absoluteFilePath(), entry.fileName());
        }
    }
    return result;
}

bool Library::canDownloadTrack(const QString &source, const QString &path) const
{
    if (!isAvailable(source, path)) return false;
    if (source.isEmpty()) {
        for (const QString &folder : m_folders)
            if (folderEnabled(folder) && isInFolder(path, folder)) return true;
        return false;
    }
    for (const SftpSource &server : m_sources)
        if (server.id == source) return server.enabled;
    return false;
}

namespace {
bool isMp3Name(const QString &path) { return QFileInfo(path).suffix().compare(QStringLiteral("mp3"), Qt::CaseInsensitive) == 0; }

QString mp3NameFor(const QString &path)
{
    const QFileInfo info(path);
    const QString base = info.completeBaseName();
    return (base.isEmpty() ? info.fileName() : base) + QStringLiteral(".mp3");
}
}

QVariantMap Library::downloadOptions(const QString &source, const QString &path) const
{
    const int row = rowFor(source, path);
    const int bitrate = row >= 0 ? m_scan.tracks.at(row).bitrate : 0;
    const QString format = QFileInfo(path).suffix().toUpper();
    QString original = format.isEmpty() ? tr("Original") : tr("Original (%1)").arg(format);
    if (!format.isEmpty() && bitrate > 0)
        original = tr("Original (%1, %2 kbps)").arg(format, QLocale().toString(qMax(1, int((bitrate + 500) / 1000))));
    QVariantMap options{{QStringLiteral("originalLabel"), original},
                        {QStringLiteral("originalFileName"), QFileInfo(path).fileName()},
                        {QStringLiteral("mp3"), false}, {QStringLiteral("mp3Label"), QString()},
                        {QStringLiteral("mp3FileName"), QString()}, {QStringLiteral("checking"), false}};
    if (source.isEmpty() || row < 0 || isMp3Name(path)) return options;
    const bool onServer = std::any_of(m_sources.cbegin(), m_sources.cend(), [&](const SftpSource &s) { return s.id == source && s.enabled; });
    if (!onServer) return options;
    const int state = m_mp3Encoders.value(source).state;
    options.insert(QStringLiteral("checking"), state == EncoderUnknown || state == EncoderChecking);
    if (state != EncoderAvailable) return options;
    options.insert(QStringLiteral("mp3"), true);
    options.insert(QStringLiteral("mp3Label"), tr("MP3 (%1 kbps)").arg(mp3KbpsForOriginal(bitrate)));
    options.insert(QStringLiteral("mp3FileName"), mp3NameFor(path));
    return options;
}

QString Library::downloadTrack(const QString &source, const QString &path, const QString &folder, bool asMp3)
{
    if (downloading()) return tr("Another track is already downloading.");
    if (!canDownloadTrack(source, path)) return tr("This track is no longer available.");
    const QString destinationFolder = allowedDownloadFolder(folder, downloadRoots());
    if (destinationFolder.isEmpty() || !QFileInfo(destinationFolder).isWritable())
        return tr("Choose a writable download folder.");
    QString name = QFileInfo(path).fileName();
    int mp3Kbps = 0;
    int durationSeconds = 0;
    if (asMp3) {
        if (!downloadOptions(source, path).value(QStringLiteral("mp3")).toBool())
            return tr("This server cannot convert this track to MP3.");
        const int row = rowFor(source, path);
        mp3Kbps = mp3KbpsForOriginal(m_scan.tracks.at(row).bitrate);
        durationSeconds = m_scan.tracks.at(row).durationSeconds;
        name = mp3NameFor(path);
    }
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..") || name.contains(QChar::Null))
        return tr("This track has an invalid filename.");
    SftpSource remote;
    for (const SftpSource &server : m_sources) {
        if (server.id == source) { remote = server; break; }
    }
    auto *worker = new TrackDownloadThread(remote, path, QDir(destinationFolder).filePath(name), mp3Kbps, durationSeconds);
    m_download = worker;
    m_downloadProgress = -1;
    m_downloadFileName = name;
    m_downloadAsMp3 = asMp3;
    m_downloadError.clear();
    connect(this, &Library::sourcesChanged, worker, [this, worker] {
        if (m_download == worker && !canDownloadTrack(worker->source.id, worker->path)) worker->cancel();
    });
    connect(worker, &TrackDownloadThread::progress, this, [this](double fraction) {
        m_downloadProgress = fraction;
        emit downloadChanged();
    });
    connect(worker, &QThread::finished, this, [this, worker] {
        switch (worker->result) {
        case TrackDownload::Saved: break;
        case TrackDownload::Cancelled: m_downloadError = tr("Download canceled."); break;
        case TrackDownload::Collision: m_downloadError = tr("A file with this name already exists. Choose another folder."); break;
        case TrackDownload::ReadFailed: m_downloadError = tr("Could not read the original track."); break;
        case TrackDownload::ConvertFailed: m_downloadError = tr("The server could not convert the track to MP3."); break;
        case TrackDownload::WriteFailed: m_downloadError = tr("Could not save the track in this folder."); break;
        }
        m_download = nullptr;
        worker->deleteLater();
        emit downloadChanged();
    });
    worker->start();
    emit downloadChanged();
    return {};
}

void Library::cancelDownload()
{
    if (m_download) m_download->cancel();
}

bool Library::addFolder(const QString &path)
{
    if (scanning()) return false;
    const QString folder = allowedFolder(path);
    if (folder.isEmpty()) return false;
    if (!m_folders.contains(folder)) {
        m_folders.append(folder);
        m_settings.setValue(QStringLiteral("localFolders"), m_folders);
        emit sourcesChanged();
    }
    rescan();
    return true;
}

QVariantList Library::localFolders() const
{
    QVariantList result;
    for (const QString &folder : m_folders) {
        int count = 0;
        for (const LocalTrack &t : m_scan.tracks) {
            if (t.sourceId.isEmpty() && isInFolder(t.path, folder)) ++count;
        }
        const uint time = m_settings.value(QStringLiteral("localScanTime"), 0).toUInt();
        result.append(QVariantMap{{QStringLiteral("path"), folder}, {QStringLiteral("available"), allowedFolder(folder) == folder},
                                  {QStringLiteral("enabled"), folderEnabled(folder)},
                                  {QStringLiteral("tracks"), count},
                                  {QStringLiteral("lastScan"), time ? QDateTime::fromTime_t(time).toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString()}});
    }
    return result;
}

void Library::removeFolder(const QString &path)
{
    if (scanning()) {
        if (m_folders.contains(path) && !m_pendingFolderRemovals.contains(path)) m_pendingFolderRemovals.append(path);
        return;
    }
    if (!m_folders.removeOne(path)) return;
    m_settings.setValue(QStringLiteral("localFolders"), m_folders);
    SourceStore::setFolderEnabled(path, true); // forget the switch
    m_disabledFolders.removeAll(path);
    QVector<LocalTrack> kept;
    for (const LocalTrack &t : m_localScan.tracks) {
        if (!t.sourceId.isEmpty() || !isInFolder(t.path, path)) kept.append(t);
    }
    m_localScan.tracks = kept;
    emit sourcesChanged();
    rescan();
    if (!scanning()) updateIndex();
}

void Library::setFolderEnabled(const QString &path, bool enabled)
{
    if (!m_folders.contains(path) || enabled == folderEnabled(path)) return;
    SourceStore::setFolderEnabled(path, enabled);
    if (enabled) m_disabledFolders.removeAll(path);
    else m_disabledFolders.append(path);
    bool known = false;
    for (const LocalTrack &t : m_localScan.tracks) known = known || (t.sourceId.isEmpty() && isInFolder(t.path, path));
    updateIndex();
    emit sourcesChanged();
    if (enabled && !known) startScan(true, false); // nothing remembered since the app started: read this folder (local only)
}

void Library::setSourceEnabled(const QString &id, bool enabled)
{
    bool known = false;
    for (SftpSource &s : m_sources) {
        if (s.id != id) continue;
        if (s.enabled == enabled) return;
        s.enabled = enabled;
        known = true;
    }
    if (!known) return;
    SourceStore::setSourceEnabled(id, enabled);
    bool cached = false;
    for (const LocalTrack &t : m_remoteTracks) cached = cached || t.sourceId == id;
    updateIndex();
    emit sourcesChanged();
    if (enabled && !cached) startScan(false, true, id); // never indexed: there is nothing to show yet
}

int Library::activeSourceCount() const
{
    int count = 0;
    for (const QString &folder : m_folders) count += folderEnabled(folder) ? 1 : 0;
    for (const SftpSource &s : m_sources) count += s.enabled ? 1 : 0;
    return count;
}

void Library::rescan() { startScan(true, true); }

// True when the library holds rows of the source from an earlier scan.
bool Library::sourceIndexed(const QString &id) const
{
    return std::any_of(m_remoteTracks.cbegin(), m_remoteTracks.cend(), [&](const LocalTrack &t) { return t.sourceId == id; });
}

// Scans the local folders (readLocal) and the servers that are switched on (readServers), or with onlyServer just that
// server. Sources that are off are never touched. What is not read keeps its rows: the finished scan publishes the
// cached rows of every source again, and the local tracks stay as they were.
void Library::startScan(bool readLocal, bool readServers, const QString &onlyServer)
{
    QVector<SftpSource> servers;
    if (readServers) {
        for (const SftpSource &s : m_sources) {
            if (s.enabled && (onlyServer.isEmpty() || s.id == onlyServer)) servers.append(s);
        }
    }
    QStringList enabledFolders;
    if (readLocal) {
        for (const auto &folder : m_folders) {
            if (folderEnabled(folder)) enabledFolders.append(folder);
        }
    }
    if (scanning() || (enabledFolders.isEmpty() && servers.isEmpty())) return;
    QStringList available;
    for (const auto &folder : enabledFolders) {
        if (allowedFolder(folder) == folder) available.append(folder);
    }
    const int unavailable = enabledFolders.size() - available.size();
    m_progress.clear();
    m_scanningSources.clear();
    for (const SftpSource &s : servers) m_scanningSources.insert(s.id);
    auto *worker = new ScanThread(available, m_folders, m_sources, servers, cacheFilePath(), m_localScan, m_disabledFolders, m_localCacheValid, readLocal);
    m_worker = worker;
    connect(worker, &ScanThread::sourceProgress, this, [this](const QString &id, const QString &text) {
        m_progress.insert(id, text);
        emit sourceProgressChanged();
    });
    connect(worker, &QThread::finished, this, [this, worker, unavailable, available, readLocal] {
        m_localScan = std::move(worker->local);
        if (readLocal) {
            m_localScan.unavailableFolders += unavailable;
            if (!available.isEmpty()) m_settings.setValue(QStringLiteral("localScanTime"), QDateTime::currentDateTime().toTime_t());
            m_settings.setValue(localCacheVersionKey, localCacheVersion);
            m_localCacheValid = true;
        }
        for (const ScanThread::SourceStatus &statusResult : worker->remote) {
            AppSettings status;
            status.beginGroup(QStringLiteral("sourceStatus/") + statusResult.id);
            status.setValue(QStringLiteral("error"), statusResult.error);
            if (statusResult.updateStats) {
                status.setValue(QStringLiteral("mode"), int(statusResult.mode));
                status.setValue(QStringLiteral("tracks"), statusResult.tracks);
                status.setValue(QStringLiteral("time"), QDateTime::currentDateTime().toTime_t());
                status.setValue(QStringLiteral("tagBytes"), statusResult.tagBytesRead);
            }
            status.endGroup();
        }
        m_remoteTracks = std::move(worker->cachedRemote);
        m_worker = nullptr;
        m_finishingScan = true;
        CoverProvider::retryMissingCovers();
        worker->deleteLater();
        updateIndex();
        emit scanChanged();
        emit sourcesChanged();
    });
    worker->start();
    emit scanChanged();
    emit sourcesChanged();
}

QUrl Library::trackUrl(int row)
{
    if (row < 0 || row >= trackCount()) return QUrl();
    const LocalTrack &track = m_scan.tracks.at(row);
    if (track.sourceId.isEmpty()) {
        if (isMp4AudioFile(QFileInfo(track.path).suffix().toLower())) {
            QFile file(track.path);
            if (!file.open(QIODevice::ReadOnly) || !hasMp4Initialization(file)) return QUrl();
        }
        return QUrl::fromLocalFile(track.path);
    }
    // About 256 kbit/s when the bitrate is unknown.
    const qint64 bytesPerSecond = track.bitrate > 0 ? track.bitrate / 8 : track.durationSeconds > 0 && track.size > 0 ? track.size / track.durationSeconds : 32000;
    return m_stream.urlFor(track.sourceId, track.path, 0, 0, bytesPerSecond);
}

namespace {
// The cover of an album may come from any of its tracks: the first track of every folder is asked first (folder artwork
// is per folder), then more tracks in album order for embedded pictures.
QString albumCoverUrl(const LocalScan &scan, const QVector<int> &rows, const QString &albumKey)
{
    constexpr int maxFolders = 8, maxMembers = 12;
    QVector<QPair<QString, QString>> members;
    QSet<int> chosen;
    QSet<QString> folders;
    for (int row : rows) {
        const LocalTrack &t = scan.tracks.at(row);
        if (folders.size() >= maxFolders) break;
        if (folders.contains(t.sourceId + QLatin1Char('\n') + QFileInfo(t.path).path())) continue;
        folders.insert(t.sourceId + QLatin1Char('\n') + QFileInfo(t.path).path());
        members.append({t.sourceId, t.path});
        chosen.insert(row);
    }
    for (int row : rows) {
        if (members.size() >= maxMembers) break;
        if (chosen.contains(row)) continue;
        members.append({scan.tracks.at(row).sourceId, scan.tracks.at(row).path});
    }
    const LocalTrack &first = scan.tracks.at(rows.first());
    return QStringLiteral("image://cover/") + CoverProvider::makeAlbumId(albumKey, members, albumCredit(first), first.album);
}
}

QString Library::coverUrl(int row) const
{
    if (row < 0 || row >= m_scan.tracks.size()) return QString();
    const QString &key = m_albumIndex.keyForRow(row);
    return albumCoverUrl(m_scan, m_albumIndex.rows(key), key);
}

QString Library::coverFileUrl(const QString &coverUrl) const
{
    const QString file = CoverProvider::cachedFile(coverUrl);
    return file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
}

QString Library::coverFor(const QString &albumKey) const
{
    const QVector<int> rows = m_albumIndex.rows(albumKey);
    return rows.isEmpty() ? QString() : albumCoverUrl(m_scan, rows, albumKey);
}

namespace {
QVariantList artistSummaries(const LocalScan &scan, const AlbumIndex &index, const QString &needle,
                             const QVariantList &unfiltered)
{
    struct Summary { QSet<QString> albums; int tracks = 0; int row = -1; };
    QHash<QString, Summary> byArtist;
    const QString needleKey = Grouping::key(needle);
    for (int i = 0; i < scan.tracks.size(); ++i) {
        if (!index.matches(i, needleKey)) continue;
        for (const QString &id : index.artists().performers(i)) {
            Summary &s = byArtist[id];
            s.albums.insert(index.keyForRow(i));
            ++s.tracks;
            if (s.row < 0) s.row = i;
        }
    }
    QVariantList result;
    if (byArtist.isEmpty()) return result;
    result.reserve(byArtist.size());
    const auto summary = [&](const QString &id, const Summary &s) {
        const QString name = index.artists().label(id);
        return QVariantMap{{QStringLiteral("name"), id}, {QStringLiteral("label"), name.isEmpty() ? Library::tr("Unknown artist") : name},
                           {QStringLiteral("albums"), s.albums.size()}, {QStringLiteral("tracks"), s.tracks},
                           {QStringLiteral("cover"), albumCoverUrl(scan, index.rows(index.keyForRow(s.row)), index.keyForRow(s.row))}};
    };
    if (needle.isEmpty()) {
        for (const QString &id : index.artists().listed()) {
            if (byArtist.contains(id)) result.append(summary(id, byArtist.value(id)));
        }
    } else {
        // Filtered summaries follow the existing artist order. A full match can reuse its summary as-is.
        for (const QVariant &entry : unfiltered) {
            const QVariantMap map = entry.toMap();
            const QString id = map.value(QStringLiteral("name")).toString();
            const auto artist = byArtist.constFind(id);
            if (artist == byArtist.cend()) continue;
            if (artist->tracks == map.value(QStringLiteral("tracks")).toInt()) result.append(entry);
            else result.append(summary(id, *artist));
        }
    }
    return result;
}

int commonAlbumYear(const LocalScan &scan, const QVector<int> &rows)
{
    QHash<int, int> years;
    for (int row : rows) {
        const int year = scan.tracks.at(row).year;
        if (year > 0) ++years[year];
    }
    int year = 0;
    int bestCount = 0;
    for (auto it = years.cbegin(); it != years.cend(); ++it) {
        if (it.value() > bestCount) {
            bestCount = it.value();
            year = it.key();
        } else if (it.value() == bestCount) {
            year = 0;
        }
    }
    return year;
}

QVariantMap albumSummary(const LocalScan &scan, const AlbumIndex &index, const QVector<int> &rows, const QString &albumKey)
{
    const QString artist = index.artists().label(index.artists().credit(rows.first()));
    const QString title = index.albumLabel(albumKey);
    return QVariantMap{{QStringLiteral("albumKey"), albumKey}, {QStringLiteral("year"), commonAlbumYear(scan, rows)},
                       {QStringLiteral("artistLabel"), artist.isEmpty() ? Library::tr("Unknown artist") : artist},
                       {QStringLiteral("label"), title.isEmpty() ? Library::tr("Unknown album") : title},
                       {QStringLiteral("tracks"), rows.size()}, {QStringLiteral("cover"), albumCoverUrl(scan, rows, albumKey)}};
}

}

QVariantList Library::artists(const QString &filter) const
{
    const QString needle = filter.trimmed();
    return needle.isEmpty() ? m_artists : artistSummaries(m_scan, m_albumIndex, needle, m_artists);
}

int Library::albumYear(const QString &albumKey) const
{
    return commonAlbumYear(m_scan, m_albumIndex.rows(albumKey));
}

QVariantList Library::albums(const QString &artist) const
{
    QVariantList result;
    for (const QString &key : m_albumIndex.keysForArtist(artist)) result.append(albumSummary(m_scan, m_albumIndex, m_albumIndex.rows(key), key));
    return result;
}

QVariantList Library::allAlbums(const QString &filter) const
{
    const QString needle = filter.trimmed();
    if (needle.isEmpty()) return m_albums;
    QVariantList result;
    const QStringList keys = m_albumIndex.keys();
    const QString needleKey = Grouping::key(needle);
    for (int i = 0; i < keys.size(); ++i) {
        const QVector<int> rows = m_albumIndex.rows(keys.at(i));
        if (std::any_of(rows.begin(), rows.end(), [&](int row) { return m_albumIndex.matches(row, needleKey); }))
            result.append(m_albums.at(i));
    }
    return result;
}

QVariantMap Library::itemFor(int row) const
{
    const LocalTrack &t = m_scan.tracks.at(row);
    return QVariantMap{{QStringLiteral("source"), t.sourceId}, {QStringLiteral("path"), t.path}, {QStringLiteral("title"), t.title},
                       {QStringLiteral("artist"), t.artist}, {QStringLiteral("duration"), t.durationSeconds}};
}

int Library::rowFor(const QString &source, const QString &path) const
{
    return m_rowByRef.value(source + QLatin1Char('\x1f') + path, -1);
}

QVariantList Library::tracks(const QString &albumKey) const
{
    QVariantList result;
    for (int row : m_albumIndex.rows(albumKey)) {
        QVariantMap item = itemFor(row);
        item.insert(QStringLiteral("row"), row);
        item.insert(QStringLiteral("number"), m_scan.tracks.at(row).number);
        result.append(item);
    }
    return result;
}

QVariantList Library::albumItems(const QString &albumKey) const
{
    QVariantList result;
    for (int row : m_albumIndex.rows(albumKey)) result.append(itemFor(row));
    return result;
}

QVariantList Library::artistItems(const QString &artist) const
{
    QVariantList result;
    for (int row : m_albumIndex.rowsForArtist(artist)) result.append(itemFor(row));
    return result;
}

QVariantList Library::allItems() const
{
    QVariantList result;
    result.reserve(m_scan.tracks.size());
    for (int row = 0; row < m_scan.tracks.size(); ++row) result.append(itemFor(row));
    return result;
}

bool Library::isAvailable(const QString &source, const QString &path) const { return rowFor(source, path) >= 0; }

bool Library::isSwitchedOff(const QString &source, const QString &path) const
{
    if (!source.isEmpty()) {
        for (const SftpSource &s : m_sources) {
            if (s.id == source) return !s.enabled;
        }
        return false;
    }
    bool inDisabledFolder = false;
    for (const QString &folder : m_folders) {
        if (!isInFolder(path, folder)) continue;
        if (folderEnabled(folder)) return false;
        inDisabledFolder = true;
    }
    return inDisabledFolder;
}

bool Library::anySwitchedOff() const
{
    if (!m_disabledFolders.isEmpty()) return true;
    for (const SftpSource &s : m_sources) {
        if (!s.enabled) return true;
    }
    return false;
}

QUrl Library::urlFor(const QString &source, const QString &path)
{
    const int row = rowFor(source, path);
    return row < 0 ? QUrl() : trackUrl(row);
}

void EncoderCheckThread::run()
{
    SshClient client;
    QString error;
    if (SourceConnect::openSource(client, source, &error) != SshClient::Ok) {
        state = Library::EncoderFailed;
        detail = error.isEmpty() ? Library::tr("cannot connect to the server") : error;
        return;
    }
    int status = -1;
    if (!client.exec(mp3 ? ffmpegMp3CheckCommand() : ffmpegCheckCommand(), QByteArray(), [](const QByteArray &) {}, &status, &error, &m_cancel)) {
        state = Library::EncoderFailed;
        detail = Library::tr("the server does not allow running commands: %1").arg(error);
        return;
    }
    if (status == 0) {
        state = Library::EncoderAvailable;
    } else {
        state = Library::EncoderMissing;
        detail = status == ffmpegMissingStatus ? Library::tr("ffmpeg not found")
               : status == opusMissingStatus && !mp3 ? Library::tr("ffmpeg has no Opus encoder")
               : status == mp3EncoderMissingStatus && mp3 ? Library::tr("ffmpeg has no MP3 encoder")
               : Library::tr("ffmpeg failed, status %1").arg(status);
    }
}

QVariantMap Library::playbackPlan(const QString &source, const QString &path) const
{
    QVariantMap plan{{QStringLiteral("mode"), QStringLiteral("original")}, {QStringLiteral("kbps"), 0},
                     {QStringLiteral("label"), QString()}, {QStringLiteral("sourceName"), QString()}, {QStringLiteral("reason"), QString()}};
    if (source.isEmpty() || qualityMode() != 1 || m_originalAllowed.contains(source)) return plan;
    for (const SftpSource &s : m_sources) {
        if (s.id != source) continue;
        plan.insert(QStringLiteral("sourceName"), s.name);
        const EncoderInfo info = m_encoders.value(source);
        if (info.state == EncoderAvailable) {
            const int kbps = opusKbpsForPreset(qualityPreset());
            const int row = rowFor(source, path);
            if (row >= 0 && originalSmallEnough(m_scan.tracks.at(row).bitrate, kbps)) {
                const QString format = QFileInfo(path).suffix().toUpper();
                plan.insert(QStringLiteral("label"), tr("%1 · Original, already small").arg(format));
                break;
            }
            plan.insert(QStringLiteral("mode"), QStringLiteral("transcode"));
            plan.insert(QStringLiteral("kbps"), kbps);
            plan.insert(QStringLiteral("label"), tr("Opus %1 kbps · Data saver").arg(kbps));
        } else if (info.state == EncoderFailed && QDateTime::currentMSecsSinceEpoch() - info.checkedAtMs >= encoderRetryMs) {
            // One failed network check must not decide the whole session: look again.
            plan.insert(QStringLiteral("mode"), QStringLiteral("check"));
        } else if (info.state == EncoderMissing || info.state == EncoderFailed) {
            plan.insert(QStringLiteral("mode"), QStringLiteral("ask"));
            plan.insert(QStringLiteral("reason"), info.detail);
        } else {
            plan.insert(QStringLiteral("mode"), QStringLiteral("check"));
        }
        break;
    }
    return plan;
}

QVariantMap Library::streamState() const
{
    const StreamCache::BufferState state = m_stream.bufferState();
    return {{QStringLiteral("active"), state.active},
            {QStringLiteral("underrun"), state.waitingMs >= 300},
            {QStringLiteral("complete"), state.complete},
            {QStringLiteral("ahead"), state.ahead},
            {QStringLiteral("reserve"), state.reserve}};
}

void Library::stopStreaming()
{
    m_stream.cache().shutdown();
}

QUrl Library::transcodedUrl(const QString &source, const QString &path, int kbps, double startSeconds)
{
    const int row = rowFor(source, path);
    if (row < 0 || source.isEmpty() || kbps <= 0) return QUrl();
    return m_stream.urlFor(source, path, kbps, startSeconds, qint64(kbps) * 125);
}

void Library::checkEncoder(const QString &source)
{
    startEncoderCheck(source, false);
}

void Library::checkMp3Encoder(const QString &source)
{
    const EncoderInfo info = m_mp3Encoders.value(source);
    if (info.state == EncoderAvailable || info.state == EncoderMissing) return;
    // One failed network check must not decide the whole session, but it is not repeated at once either.
    if (info.state == EncoderFailed && QDateTime::currentMSecsSinceEpoch() - info.checkedAtMs < encoderRetryMs) return;
    startEncoderCheck(source, true);
}

void Library::startEncoderCheck(const QString &source, bool mp3)
{
    QHash<QString, EncoderInfo> &infos = mp3 ? m_mp3Encoders : m_encoders;
    if (infos.value(source).state == EncoderChecking) return;
    for (const SftpSource &s : m_sources) {
        if (s.id != source || !s.enabled) continue;
        infos[source].state = EncoderChecking;
        auto *thread = new EncoderCheckThread(s, mp3);
        m_encoderThreads.append(thread);
        connect(thread, &QThread::finished, this, [this, thread, source, mp3] {
            m_encoderThreads.removeOne(thread);
            EncoderInfo &info = mp3 ? m_mp3Encoders[source] : m_encoders[source];
            info.state = thread->state;
            info.detail = thread->detail;
            info.checkedAtMs = QDateTime::currentMSecsSinceEpoch();
            thread->deleteLater();
            if (mp3) {
                emit downloadOptionsChanged(source);
            } else {
                emit encoderChanged(source);
                emit sourcesChanged();
            }
        });
        thread->start();
        if (mp3) emit downloadOptionsChanged(source);
        else emit sourcesChanged();
        return;
    }
}

void Library::allowOriginal(const QString &source) { m_originalAllowed.insert(source); }

QVariantMap Library::infoFor(const QString &source, const QString &path) const
{
    const int row = rowFor(source, path);
    return row < 0 ? QVariantMap() : trackInfo(row);
}

namespace {
QString queuePositionFilePath() { return QDir(SourceStore::dataDirectory()).filePath(QStringLiteral("queue-position.json")); }
QString queueFilePath() { return QDir(SourceStore::dataDirectory()).filePath(QStringLiteral("queue.json")); }

TrackRef refFromVariant(const QVariant &value)
{
    const QVariantMap m = value.toMap();
    return {m.value(QStringLiteral("source")).toString(), m.value(QStringLiteral("path")).toString(),
            m.value(QStringLiteral("title")).toString(), m.value(QStringLiteral("artist")).toString(),
            qMax(0, m.value(QStringLiteral("orig")).toInt())};
}
}

void Library::saveQueue(const QVariantList &items, int index, qint64 positionMs, bool shuffle, int repeat)
{
    QueueState state;
    for (const QVariant &item : items) {
        const TrackRef ref = refFromVariant(item);
        if (!ref.path.isEmpty()) state.items.append(ref);
    }
    state.index = state.items.isEmpty() ? -1 : qBound(0, index, state.items.size() - 1);
    state.positionMs = qMax<qint64>(0, positionMs);
    state.shuffle = shuffle;
    state.repeat = repeat;
    QSaveFile file(queueFilePath());
    if (!file.open(QIODevice::WriteOnly)) return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(serializeQueue(state));
    file.commit();
    QFile::remove(queuePositionFilePath()); // the full file is the newest state now
}

void Library::saveQueuePosition(int count, int index, qint64 positionMs, bool shuffle, int repeat)
{
    QSaveFile file(queuePositionFilePath());
    if (!file.open(QIODevice::WriteOnly)) return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("count"), count}, {QStringLiteral("index"), index},
                                         {QStringLiteral("position"), double(qMax<qint64>(0, positionMs))},
                                         {QStringLiteral("shuffle"), shuffle}, {QStringLiteral("repeat"), repeat}}).toJson(QJsonDocument::Compact));
    file.commit();
}

QVariantMap Library::loadQueue() const
{
    QueueState state;
    QFile file(queueFilePath());
    if (file.open(QIODevice::ReadOnly)) state = parseQueue(file.read(64 * 1024 * 1024));
    QFile positionFile(queuePositionFilePath());
    if (!state.items.isEmpty() && positionFile.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(positionFile.read(4096)).object();
        const int repeat = o.value(QStringLiteral("repeat")).toInt(-1);
        if (o.value(QStringLiteral("count")).toInt(-1) == state.items.size() && repeat >= 0 && repeat <= 2) {
            state.index = qBound(0, o.value(QStringLiteral("index")).toInt(), state.items.size() - 1);
            state.positionMs = qMax<qint64>(0, qint64(o.value(QStringLiteral("position")).toDouble()));
            state.shuffle = o.value(QStringLiteral("shuffle")).toBool();
            state.repeat = repeat;
        }
    }
    QVariantList items;
    for (const TrackRef &ref : state.items) {
        items.append(QVariantMap{{QStringLiteral("source"), ref.sourceId}, {QStringLiteral("path"), ref.path},
                                 {QStringLiteral("title"), ref.title}, {QStringLiteral("artist"), ref.artist},
                                 {QStringLiteral("orig"), ref.origin}});
    }
    return QVariantMap{{QStringLiteral("items"), items}, {QStringLiteral("index"), state.index},
                       {QStringLiteral("position"), state.positionMs}, {QStringLiteral("shuffle"), state.shuffle},
                       {QStringLiteral("repeat"), state.repeat}};
}

int Library::advance(const QVariantList &items, int current, int step, int repeat, bool userInitiated) const
{
    QVector<bool> available;
    available.reserve(items.size());
    for (const QVariant &item : items) {
        const TrackRef ref = refFromVariant(item);
        available.append(isAvailable(ref.sourceId, ref.path));
    }
    return advanceIndex(available, current, step, repeat, userInitiated);
}

QVariantList Library::shufflePermutation(int count, int keep) const
{
    QVariantList result;
    std::random_device device;
    for (int i : shuffleOrder(count, keep, device())) result.append(i);
    return result;
}

QVariantList Library::unshufflePermutation(const QVariantList &originalPositions) const
{
    QVector<int> positions;
    for (const QVariant &p : originalPositions) positions.append(p.toInt());
    QVariantList result;
    for (int i : unshuffleOrder(positions)) result.append(i);
    return result;
}

PlaylistStore *Library::playlistStore() const
{
    if (!m_playlists) m_playlists.reset(new PlaylistStore(cacheFilePath()));
    return m_playlists->isOpen() ? m_playlists.get() : nullptr;
}

QVariantList Library::playlists() const
{
    QVariantList result;
    if (PlaylistStore *store = playlistStore()) {
        const bool filter = anySwitchedOff();
        for (const PlaylistInfo &p : store->playlists()) {
            int count = p.count;
            if (filter && count > 0) {
                count = 0;
                for (const PlaylistEntry &e : store->entries(p.id)) count += isSwitchedOff(e.ref.sourceId, e.ref.path) ? 0 : 1;
                if (count == 0) continue; // every entry comes from a switched-off source: hidden until one is switched on
            }
            result.append(QVariantMap{{QStringLiteral("id"), double(p.id)}, {QStringLiteral("name"), p.name}, {QStringLiteral("count"), count}});
        }
    }
    return result;
}

double Library::createPlaylist(const QString &name)
{
    PlaylistStore *store = playlistStore();
    const qint64 id = store ? store->create(name) : -1;
    if (id >= 0) emit playlistsChanged();
    return double(id);
}

bool Library::renamePlaylist(double id, const QString &name)
{
    PlaylistStore *store = playlistStore();
    const bool ok = store && store->rename(qint64(id), name);
    if (ok) emit playlistsChanged();
    return ok;
}

bool Library::deletePlaylist(double id)
{
    PlaylistStore *store = playlistStore();
    const bool ok = store && store->remove(qint64(id));
    if (ok) emit playlistsChanged();
    return ok;
}

QString Library::playlistName(double id) const
{
    PlaylistStore *store = playlistStore();
    return store ? store->name(qint64(id)) : QString();
}

QVariantList Library::playlistEntries(double id) const { return playlistEntriesOf(id, false); }

QVariantList Library::playlistEntriesOf(double id, bool includeSwitchedOff) const
{
    QVariantList result;
    PlaylistStore *store = playlistStore();
    if (!store) return result;
    int position = -1;
    for (const PlaylistEntry &e : store->entries(qint64(id))) {
        ++position;
        if (!includeSwitchedOff && isSwitchedOff(e.ref.sourceId, e.ref.path)) continue;
        const int row = rowFor(e.ref.sourceId, e.ref.path);
        QString title = e.ref.title, artist = e.ref.artist;
        int duration = e.durationSeconds;
        if (row >= 0) {
            const LocalTrack &t = m_scan.tracks.at(row);
            title = t.title;
            artist = t.artist;
            duration = t.durationSeconds;
        }
        if (title.isEmpty()) title = QFileInfo(e.ref.path).completeBaseName();
        result.append(QVariantMap{{QStringLiteral("position"), position}, {QStringLiteral("source"), e.ref.sourceId},
                                  {QStringLiteral("path"), e.ref.path}, {QStringLiteral("title"), title}, {QStringLiteral("artist"), artist},
                                  {QStringLiteral("duration"), duration}, {QStringLiteral("available"), row >= 0}});
    }
    return result;
}

bool Library::addToPlaylist(double id, const QVariantList &items)
{
    PlaylistStore *store = playlistStore();
    if (!store) return false;
    QVector<PlaylistEntry> entries;
    for (const QVariant &item : items) {
        PlaylistEntry e;
        e.ref = refFromVariant(item);
        if (e.ref.path.isEmpty()) continue;
        e.durationSeconds = item.toMap().value(QStringLiteral("duration")).toInt();
        const int row = rowFor(e.ref.sourceId, e.ref.path);
        if (row >= 0) {
            const LocalTrack &t = m_scan.tracks.at(row);
            e.ref.title = t.title;
            e.ref.artist = t.artist;
            e.durationSeconds = t.durationSeconds;
        }
        entries.append(e);
    }
    const bool ok = store->append(qint64(id), entries);
    if (ok) emit playlistsChanged();
    return ok;
}

bool Library::removeFromPlaylist(double id, int position)
{
    PlaylistStore *store = playlistStore();
    const bool ok = store && store->removeAt(qint64(id), position);
    if (ok) emit playlistsChanged();
    return ok;
}

bool Library::movePlaylistEntry(double id, int from, int to)
{
    PlaylistStore *store = playlistStore();
    const bool ok = store && store->move(qint64(id), from, to);
    if (ok) emit playlistsChanged();
    return ok;
}

QString Library::exportDirectory() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QStringLiteral("Shellbeat"));
}

QVariantMap Library::exportPlaylist(double id)
{
    PlaylistStore *store = playlistStore();
    const QString name = store ? store->name(qint64(id)) : QString();
    if (name.isEmpty()) return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Playlist not found")}};
    QVector<M3uEntry> entries;
    for (const QVariant &value : playlistEntriesOf(id, true)) {
        const QVariantMap e = value.toMap();
        M3uEntry entry;
        const QString source = e.value(QStringLiteral("source")).toString();
        const QString path = e.value(QStringLiteral("path")).toString();
        if (source.isEmpty()) {
            entry.location = path;
        } else {
            bool found = false;
            for (const SftpSource &s : m_sources) {
                if (s.id == source) { entry.location = sftpUri(s.host, s.port, path); found = true; }
            }
            if (!found) continue; // the server was removed; its address is unknown
        }
        entry.title = e.value(QStringLiteral("title")).toString();
        entry.artist = e.value(QStringLiteral("artist")).toString();
        entry.durationSeconds = e.value(QStringLiteral("duration")).toInt();
        entries.append(entry);
    }
    QDir dir(exportDirectory());
    if (!dir.mkpath(QStringLiteral("."))) return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Could not create the folder %1").arg(dir.path())}};
    const QString target = dir.filePath(m3uFileName(name));
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly)) return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Could not write the file")}};
    file.write(buildM3u8(entries));
    if (!file.commit()) return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Could not write the file")}};
    return QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("path"), target}};
}

QVariantMap Library::trackInfo(int row) const
{
    if (row < 0 || row >= m_scan.tracks.size()) return {};
    const LocalTrack &t = m_scan.tracks.at(row);
    QString source = tr("Local");
    if (!t.sourceId.isEmpty()) {
        source = tr("SFTP");
        for (const SftpSource &s : m_sources) {
            if (s.id == t.sourceId) {
                source = tr("SFTP") + QStringLiteral(" · ") + s.name;
                if (SourceConnect::AddressPreference::shared().alternativeInUse(s.id)) source += QStringLiteral(" · ") + tr("Alternative address");
            }
        }
    }
    const QString &albumKey = m_albumIndex.keyForRow(row);
    const int firstRow = m_albumIndex.rows(albumKey).first();
    const QString credit = m_albumIndex.artists().label(m_albumIndex.artists().credit(firstRow));
    const QString albumTitle = m_albumIndex.albumLabel(albumKey);
    return QVariantMap{{QStringLiteral("title"), t.title}, {QStringLiteral("artist"), t.artist}, {QStringLiteral("album"), t.album},
                       {QStringLiteral("albumKey"), albumKey},
                       {QStringLiteral("albumArtistLabel"), credit.isEmpty() ? tr("Unknown artist") : credit},
                       {QStringLiteral("artistLabel"), t.artist.isEmpty() ? tr("Unknown artist") : t.artist},
                       {QStringLiteral("albumLabel"), albumTitle.isEmpty() ? tr("Unknown album") : albumTitle},
                       {QStringLiteral("number"), t.number}, {QStringLiteral("duration"), t.durationSeconds},
                       {QStringLiteral("indexedDurationMs"), t.indexedDurationMs}, {QStringLiteral("bitrate"), t.bitrate},
                       {QStringLiteral("format"), QFileInfo(t.path).suffix().toUpper()}, {QStringLiteral("source"), source},
                       {QStringLiteral("cover"), coverUrl(row)}};
}

QVariantMap Library::sourceStatus(const SftpSource &source) const
{
    AppSettings status;
    status.beginGroup(QStringLiteral("sourceStatus/") + source.id);
    QVariantMap map;
    map.insert(QStringLiteral("tracks"), status.value(QStringLiteral("tracks"), 0).toInt());
    map.insert(QStringLiteral("modeLabel"), modeLabel(status.value(QStringLiteral("mode"), 0).toInt()));
    const uint time = status.value(QStringLiteral("time"), 0).toUInt();
    map.insert(QStringLiteral("lastScan"), time ? QDateTime::fromTime_t(time).toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString());
    map.insert(QStringLiteral("error"), status.value(QStringLiteral("error")).toString());
    map.insert(QStringLiteral("warning"), SourceConnect::AddressPreference::shared().warning(source));
    map.insert(QStringLiteral("scanning"), scanning() && m_scanningSources.contains(source.id));
    map.insert(QStringLiteral("progress"), m_progress.value(source.id));
    return map;
}

QVariantList Library::sftpSources() const
{
    QVariantList result;
    for (const SftpSource &s : m_sources) {
        QVariantMap map = sourceStatus(s);
        map.insert(QStringLiteral("id"), s.id);
        map.insert(QStringLiteral("name"), s.name);
        map.insert(QStringLiteral("host"), s.host);
        map.insert(QStringLiteral("port"), s.port);
        map.insert(QStringLiteral("user"), s.user);
        map.insert(QStringLiteral("root"), s.root);
        map.insert(QStringLiteral("useKey"), s.useKey);
        map.insert(QStringLiteral("scanMode"), s.scanMode);
        map.insert(QStringLiteral("enabled"), s.enabled);
        const EncoderInfo encoder = m_encoders.value(s.id);
        map.insert(QStringLiteral("encoderState"), encoder.state);
        map.insert(QStringLiteral("encoderDetail"), encoder.detail);
        result.append(map);
    }
    return result;
}

QVariantMap Library::sourceDraft(const QString &id) const
{
    SftpSource s;
    bool existing = false;
    for (const SftpSource &candidate : m_sources) {
        if (candidate.id == id) { s = candidate; existing = true; }
    }
    if (!existing) { s = SftpSource(); s.id = SourceStore::newId(); }
    return QVariantMap{{QStringLiteral("id"), s.id}, {QStringLiteral("name"), s.name}, {QStringLiteral("host"), s.host},
                       {QStringLiteral("port"), s.port}, {QStringLiteral("user"), s.user}, {QStringLiteral("root"), s.root},
                       {QStringLiteral("useKey"), s.useKey}, {QStringLiteral("scanMode"), s.scanMode},
                       {QStringLiteral("alternative"), s.hasAlternative() ? SourceStore::formatAddress(s.altHost, s.altPort) : QString()},
                       {QStringLiteral("existing"), existing}};
}

bool Library::hasKey(const QString &id) const { return SourceStore::hasKey(id); }

bool Library::hasSecret(const QString &id, const QString &kind) const { return !SourceStore::readSecret(id, kind).isEmpty(); }

QString Library::importKey(const QString &id, const QString &path)
{
    const QString error = SourceStore::importKey(id, path);
    return error.isEmpty() ? QString() : tr("Key import failed: %1").arg(error);
}

SftpSource Library::sourceFromFields(const QVariantMap &f, QString *error) const
{
    SftpSource s;
    s.id = f.value(QStringLiteral("id")).toString();
    s.name = f.value(QStringLiteral("name")).toString().trimmed();
    s.host = f.value(QStringLiteral("host")).toString().trimmed();
    s.port = f.value(QStringLiteral("port")).toInt();
    s.user = f.value(QStringLiteral("user")).toString().trimmed();
    s.root = f.value(QStringLiteral("root")).toString().trimmed();
    s.useKey = f.value(QStringLiteral("useKey")).toBool();
    s.scanMode = f.value(QStringLiteral("scanMode")).toInt() == 1 ? 1 : 0;
    const QString alternative = f.value(QStringLiteral("alternative")).toString().trimmed();
    bool alternativeValid = true;
    if (!alternative.isEmpty()) {
        alternativeValid = SourceStore::parseAddress(alternative, &s.altHost, &s.altPort);
        // The same address as the main one is no alternative.
        if (alternativeValid && s.altHost.compare(s.host, Qt::CaseInsensitive) == 0 && (s.altPort == 0 || s.altPort == s.port)) {
            s.altHost.clear();
            s.altPort = 0;
        }
        if (alternativeValid && s.altPort == s.port) s.altPort = 0; // "same as the main port" is stored as such
    }
    if (!SourceStore::isValidId(s.id)) *error = tr("Invalid source");
    else if (s.host.isEmpty() || s.host.contains(QLatin1Char('/')) || s.host.contains(QChar(0))
             || s.host.contains(QRegularExpression(QStringLiteral("[\\s@#?\\[\\]]")))) *error = tr("Enter a host name");
    else if (s.port < 1 || s.port > 65535) *error = tr("The port must be between 1 and 65535");
    else if (s.user.isEmpty()) *error = tr("Enter a user name");
    else if (s.root.isEmpty()) *error = tr("Enter the remote music folder");
    else if (!alternativeValid) *error = tr("Enter the alternative address as a host name or address, optionally followed by :port");
    else if (s.name.isEmpty()) s.name = s.host;
    return s;
}

QString Library::saveSftpSource(const QVariantMap &fields)
{
    if (scanning()) return tr("Wait for the scan to finish");
    QString error;
    const SftpSource source = sourceFromFields(fields, &error);
    if (!error.isEmpty()) return error;
    if (source.useKey && !SourceStore::hasKey(source.id)) return tr("Import a private key file");
    bool replaced = false;
    bool enabled = true;
    SftpSource previous;
    for (SftpSource &existing : m_sources) {
        if (existing.id != source.id) continue;
        previous = existing;
        const bool wasEnabled = existing.enabled; // editing does not switch a source on or off
        existing = source;
        existing.enabled = wasEnabled;
        enabled = wasEnabled;
        replaced = true;
    }
    if (!replaced) m_sources.append(source);
    const QString password = fields.value(QStringLiteral("password")).toString();
    const QString passphrase = fields.value(QStringLiteral("passphrase")).toString();
    if (!source.useKey) {
        QFile::remove(SourceStore::keyFilePath(source.id)); // switched to a password: the imported key is not kept
        if (!password.isEmpty()) SourceStore::writeSecret(source.id, QStringLiteral("password"), password);
        SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), QString());
    } else {
        if (!passphrase.isEmpty()) SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), passphrase);
        else if (fields.value(QStringLiteral("clearPassphrase")).toBool()) SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), QString());
        SourceStore::writeSecret(source.id, QStringLiteral("password"), QString());
    }
    SourceStore::saveSources(m_sources);
    m_encoders.remove(source.id);
    m_mp3Encoders.remove(source.id);
    m_originalAllowed.remove(source.id);
    // The address that worked last may not exist any more; the pin of an alternative address nobody uses goes away.
    SourceConnect::AddressPreference::shared().forget(source.id);
    // Every connection reads the saved login again; the cover session and its "could not connect" memory do not.
    CoverProvider::forgetSource(source.id);
    if (replaced && (previous.host != source.host || previous.port != source.port)) forgetUnusedPin(previous.host, previous.port);
    if (replaced && previous.hasAlternative()) forgetUnusedPin(previous.altHost, previous.alternativePort());
    emit sourcesChanged();
    // Only this source is read again, and only when the edit changes what is found or how it is read; a new login or a
    // new name does not. A source with nothing in the library yet is read in any case.
    if (enabled && (!replaced || SourceStore::sourceChangeNeedsRescan(previous, source) || !sourceIndexed(source.id)))
        startScan(false, true, source.id);
    return {};
}

void Library::forgetUnusedPin(const QString &host, int port)
{
    const auto same = [&](const QString &otherHost, int otherPort) {
        return otherPort == port && otherHost.compare(host, Qt::CaseInsensitive) == 0;
    };
    const bool used = std::any_of(m_sources.cbegin(), m_sources.cend(), [&](const SftpSource &other) {
        return same(other.host, other.port) || (other.hasAlternative() && same(other.altHost, other.alternativePort()));
    });
    if (!used) SourceStore::forgetFingerprint(host, port);
}

void Library::removeSftpSource(const QString &id)
{
    if (scanning()) {
        if (!m_pendingSourceRemovals.contains(id)) m_pendingSourceRemovals.append(id);
        return;
    }
    for (int i = 0; i < m_sources.size(); ++i) {
        if (m_sources.at(i).id != id) continue;
        const SftpSource removed = m_sources.at(i);
        m_sources.remove(i);
        SourceStore::saveSources(m_sources);
        // The pinned host key goes with the last server that uses that host and port (as its main or alternative
        // address), so a re-installed server can be added again.
        forgetUnusedPin(removed.host, removed.port);
        if (removed.hasAlternative()) forgetUnusedPin(removed.altHost, removed.alternativePort());
        SourceConnect::AddressPreference::shared().forget(id);
        m_encoders.remove(id);
        m_mp3Encoders.remove(id);
        m_originalAllowed.remove(id);
        SourceStore::removeSourceData(id);
        TrackCache cache(cacheFilePath());
        cache.removeSource(id);
        loadCachedRemoteTracks();
        updateIndex();
        emit sourcesChanged();
        return;
    }
}

void Library::testConnection(const QVariantMap &fields)
{
    if (m_test) return;
    QString error;
    const SftpSource source = sourceFromFields(fields, &error);
    if (!error.isEmpty()) { emit testFinished(false, error, QString(), false, false, QString(), 0); return; }
    SshTarget target;
    target.host = source.host;
    target.port = source.port;
    target.user = source.user;
    target.useKey = source.useKey;
    if (source.useKey) {
        if (!SourceStore::hasKey(source.id)) { emit testFinished(false, tr("Import a private key file"), QString(), false, false, QString(), 0); return; }
        target.keyPath = SourceStore::keyFilePath(source.id);
        const QString typed = fields.value(QStringLiteral("passphrase")).toString();
        target.passphrase = typed.isEmpty() ? SourceStore::readSecret(source.id, QStringLiteral("passphrase")) : typed;
    } else {
        const QString typed = fields.value(QStringLiteral("password")).toString();
        target.password = typed.isEmpty() ? SourceStore::readSecret(source.id, QStringLiteral("password")) : typed;
    }
    auto *test = new ConnectionTestThread(source, target);
    m_test = test;
    connect(test, &QThread::finished, this, [this, test, source] {
        m_test = nullptr;
        emit testChanged();
        emit testFinished(test->ok, test->message, test->fingerprint, test->needsTrust, test->changedKey, source.host, source.port);
        if (test->alternativeTested)
            emit alternativeTestFinished(test->alternativeOk, test->alternativeMessage, test->alternativeFingerprint,
                                         test->mainFingerprint, test->alternativeMismatch);
        test->deleteLater();
    });
    test->start();
    emit testChanged();
}

void Library::trustHost(const QString &host, int port, const QString &fingerprint)
{
    if (fingerprint.startsWith(QLatin1String("SHA256:")) && !host.isEmpty() && port > 0 && port < 65536)
        SourceStore::trustFingerprint(host.trimmed(), port, fingerprint);
}

QString Library::trustedHostKey(const QString &host, int port) const
{
    return SourceStore::trustedFingerprint(host.trimmed(), port);
}

void Library::replaceTrustedHost(const QString &host, int port, const QString &fingerprint)
{
    trustHost(host, port, fingerprint);
}

int Library::qualityMode() const
{
    return qBound(0, m_settings.value(QStringLiteral("qualityMode"), 0).toInt(), 1);
}

void Library::setQualityMode(int mode)
{
    if (mode < 0 || mode > 1 || mode == qualityMode()) return;
    m_settings.setValue(QStringLiteral("qualityMode"), mode);
    emit qualityChanged();
}

int Library::qualityPreset() const
{
    return qBound(0, m_settings.value(QStringLiteral("qualityPreset"), 1).toInt(), 4);
}

void Library::setQualityPreset(int preset)
{
    if (preset < 0 || preset > 4 || preset == qualityPreset()) return;
    m_settings.setValue(QStringLiteral("qualityPreset"), preset);
    emit qualityChanged();
}

bool Library::hideDuplicates() const
{
    return m_settings.value(QStringLiteral("hideDuplicates"), true).toBool();
}

void Library::setHideDuplicates(bool hide)
{
    if (hide == hideDuplicates()) return;
    m_settings.setValue(QStringLiteral("hideDuplicates"), hide);
    updateIndex();
}

bool Library::nowPlayingLyrics() const
{
    return m_settings.value(QStringLiteral("nowPlayingLyrics"), false).toBool();
}

void Library::setNowPlayingLyrics(bool show)
{
    if (show == nowPlayingLyrics()) return;
    m_settings.setValue(QStringLiteral("nowPlayingLyrics"), show);
    emit nowPlayingLyricsChanged();
}

bool Library::onlineCovers() const { return m_settings.value(QStringLiteral("online/covers"), false).toBool(); }
bool Library::onlineLyrics() const { return m_settings.value(QStringLiteral("online/lyrics"), false).toBool(); }
bool Library::onlineTabs() const { return m_settings.value(QStringLiteral("online/tabs"), false).toBool(); }

void Library::setOnlineCovers(bool on)
{
    if (on == onlineCovers()) return;
    m_settings.setValue(QStringLiteral("online/covers"), on);
    emit onlineChanged();
}

void Library::setOnlineLyrics(bool on)
{
    if (on == onlineLyrics()) return;
    m_settings.setValue(QStringLiteral("online/lyrics"), on);
    emit onlineChanged();
}

void Library::setOnlineTabs(bool on)
{
    if (on == onlineTabs()) return;
    m_settings.setValue(QStringLiteral("online/tabs"), on);
    emit onlineChanged();
}
