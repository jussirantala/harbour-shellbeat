#include "library.h"

#include "coverprovider.h"
#include "ffprobe.h"

#include <QDateTime>
#include <QSet>
#include <algorithm>
#include <QDir>
#include <QFileInfo>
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
}

void ScanThread::run()
{
    local = scanLocalMusic(m_folders);
    if (m_sources.isEmpty()) return;
    TrackCache cache(m_cachePath);
    for (const SftpSource &source : m_sources) {
        if (m_cancel) break;
        const QString id = source.id;
        remote.append(scanSftpSource(source, SourceStore::targetFor(source),
                                     SourceStore::trustedFingerprint(source.host, source.port), cache,
                                     [this, id](const QString &text) { emit sourceProgress(id, text); }, &m_cancel));
    }
}

void ConnectionTestThread::run()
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
    const bool shell = client.exec(ffprobeCheckCommand(), QByteArray(), [](const QByteArray &) {}, &status, &execError);
    ok = true;
    message = Library::tr("Connected. Music folder found. Server scan: %1.")
                  .arg(shell && status == 0 ? Library::tr("ffprobe available") : Library::tr("not available, SFTP fallback will be used"));
}

Library::Library(QObject *parent)
    : QObject(parent),
      m_folders(m_settings.value(QStringLiteral("localFolders")).toStringList()),
      m_sources(SourceStore::loadSources())
{
    SourceStore::removeOrphanKeys();
    m_stream.start();
    loadCachedRemoteTracks();
    mergeScan();
    if (!m_folders.isEmpty()) rescan();
}

Library::~Library()
{
    if (m_worker) {
        m_worker->cancel();
        m_worker->wait();
        delete m_worker;
    }
    if (m_test) {
        m_test->wait();
        delete m_test;
    }
}

void Library::loadCachedRemoteTracks()
{
    m_remoteTracks.clear();
    if (m_sources.isEmpty()) return;
    TrackCache cache(cacheFilePath());
    for (const SftpSource &source : m_sources) {
        const QHash<QString, LocalTrack> cached = cache.load(source.id);
        for (auto it = cached.constBegin(); it != cached.constEnd(); ++it) m_remoteTracks.append(it.value());
    }
}

void Library::mergeScan()
{
    const int unavailable = m_localScan.unavailableFolders;
    m_scan.tracks = m_localScan.tracks + m_remoteTracks;
    m_scan.unavailableFolders = unavailable;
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
    for (const QString &folder : m_folders)
        result.append(QVariantMap{{QStringLiteral("path"), folder}, {QStringLiteral("available"), allowedFolder(folder) == folder}});
    return result;
}

void Library::removeFolder(const QString &path)
{
    if (scanning() || !m_folders.removeOne(path)) return;
    m_settings.setValue(QStringLiteral("localFolders"), m_folders);
    m_localScan = LocalScan();
    emit sourcesChanged();
    rescan();
    if (!scanning()) { mergeScan(); emit scanChanged(); }
}

void Library::rescan()
{
    if (scanning() || (m_folders.isEmpty() && m_sources.isEmpty())) return;
    QStringList available;
    for (const auto &folder : m_folders) {
        if (allowedFolder(folder) == folder) available.append(folder);
    }
    const int unavailable = m_folders.size() - available.size();
    m_progress.clear();
    auto *worker = new ScanThread(available, m_sources, cacheFilePath());
    m_worker = worker;
    connect(worker, &ScanThread::sourceProgress, this, [this](const QString &id, const QString &text) {
        m_progress.insert(id, text);
        emit sourcesChanged();
    });
    connect(worker, &QThread::finished, this, [this, worker, unavailable] {
        m_localScan = std::move(worker->local);
        m_localScan.unavailableFolders += unavailable;
        for (const SourceScanResult &result : worker->remote) {
            AppSettings status;
            status.beginGroup(QStringLiteral("sourceStatus/") + result.sourceId);
            status.setValue(QStringLiteral("error"), result.error);
            if (result.complete || result.mode != SourceScanResult::ModeNone || result.error.isEmpty()) {
                status.setValue(QStringLiteral("mode"), int(result.mode));
                status.setValue(QStringLiteral("tracks"), result.tracks.size());
                status.setValue(QStringLiteral("time"), QDateTime::currentDateTime().toTime_t());
                status.setValue(QStringLiteral("tagBytes"), result.tagBytesRead);
            }
            status.endGroup();
        }
        m_worker = nullptr;
        m_progress.clear();
        worker->deleteLater();
        loadCachedRemoteTracks();
        mergeScan();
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
    if (track.sourceId.isEmpty()) return QUrl::fromLocalFile(track.path);
    return m_stream.urlFor(track.sourceId, track.path);
}

QString Library::coverUrl(int row) const
{
    if (row < 0 || row >= m_scan.tracks.size()) return QString();
    const LocalTrack &t = m_scan.tracks.at(row);
    return QStringLiteral("image://cover/") + CoverProvider::makeId(t.sourceId, t.path, t.artist, t.album);
}

QString Library::coverFor(const QString &artist, const QString &album) const
{
    const QVector<int> rows = trackRows(m_scan, artist, album);
    return rows.isEmpty() ? QString() : coverUrl(rows.first());
}

namespace {
bool matches(const LocalTrack &t, const QString &needle)
{
    return needle.isEmpty() || t.title.contains(needle, Qt::CaseInsensitive) || t.artist.contains(needle, Qt::CaseInsensitive)
           || t.album.contains(needle, Qt::CaseInsensitive);
}
}

QVariantList Library::artists(const QString &filter) const
{
    struct Summary { QSet<QString> albums; int tracks = 0; int row = -1; };
    QHash<QString, Summary> byArtist;
    const QString needle = filter.trimmed();
    for (int i = 0; i < m_scan.tracks.size(); ++i) {
        const LocalTrack &t = m_scan.tracks.at(i);
        if (!matches(t, needle)) continue;
        Summary &s = byArtist[t.artist];
        s.albums.insert(t.album);
        ++s.tracks;
        if (s.row < 0) s.row = i;
    }
    QStringList names = byArtist.keys();
    std::sort(names.begin(), names.end(), nameLess);
    QVariantList result;
    for (const QString &name : names) {
        const Summary &s = byArtist[name];
        result.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("label"), name.isEmpty() ? tr("Unknown artist") : name},
                                  {QStringLiteral("albums"), s.albums.size()}, {QStringLiteral("tracks"), s.tracks},
                                  {QStringLiteral("cover"), coverUrl(s.row)}});
    }
    return result;
}

QVariantMap Library::albumSummary(const QString &artist, const QString &album, int tracks) const
{
    return QVariantMap{{QStringLiteral("artist"), artist}, {QStringLiteral("artistLabel"), artist.isEmpty() ? tr("Unknown artist") : artist},
                       {QStringLiteral("name"), album}, {QStringLiteral("label"), album.isEmpty() ? tr("Unknown album") : album},
                       {QStringLiteral("tracks"), tracks}, {QStringLiteral("cover"), coverFor(artist, album)}};
}

QVariantList Library::albums(const QString &artist) const
{
    QVariantList result;
    for (const QString &name : albumNames(m_scan, artist)) result.append(albumSummary(artist, name, trackRows(m_scan, artist, name).size()));
    return result;
}

QVariantList Library::allAlbums(const QString &filter) const
{
    QHash<QPair<QString, QString>, int> counts;
    const QString needle = filter.trimmed();
    for (const LocalTrack &t : m_scan.tracks) {
        if (matches(t, needle)) ++counts[qMakePair(t.album, t.artist)];
    }
    QList<QPair<QString, QString>> keys = counts.keys();
    std::sort(keys.begin(), keys.end(), [](const QPair<QString, QString> &a, const QPair<QString, QString> &b) {
        return a.first != b.first ? nameLess(a.first, b.first) : nameLess(a.second, b.second);
    });
    QVariantList result;
    for (const auto &key : keys) result.append(albumSummary(key.second, key.first, counts.value(key)));
    return result;
}

QVariantList Library::tracks(const QString &artist, const QString &album) const
{
    QVariantList result;
    for (int row : trackRows(m_scan, artist, album)) {
        const LocalTrack &t = m_scan.tracks.at(row);
        result.append(QVariantMap{{QStringLiteral("row"), row}, {QStringLiteral("title"), t.title}, {QStringLiteral("number"), t.number},
                                  {QStringLiteral("duration"), t.durationSeconds}});
    }
    return result;
}

QVariantMap Library::trackInfo(int row) const
{
    if (row < 0 || row >= m_scan.tracks.size()) return {};
    const LocalTrack &t = m_scan.tracks.at(row);
    QString source = tr("Local");
    if (!t.sourceId.isEmpty()) {
        source = tr("SFTP");
        for (const SftpSource &s : m_sources) {
            if (s.id == t.sourceId) source = tr("SFTP") + QStringLiteral(" · ") + s.name;
        }
    }
    return QVariantMap{{QStringLiteral("title"), t.title}, {QStringLiteral("artist"), t.artist}, {QStringLiteral("album"), t.album},
                       {QStringLiteral("artistLabel"), t.artist.isEmpty() ? tr("Unknown artist") : t.artist},
                       {QStringLiteral("albumLabel"), t.album.isEmpty() ? tr("Unknown album") : t.album},
                       {QStringLiteral("number"), t.number}, {QStringLiteral("duration"), t.durationSeconds},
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
    map.insert(QStringLiteral("scanning"), scanning());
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
    if (!SourceStore::isValidId(s.id)) *error = tr("Invalid source");
    else if (s.host.isEmpty() || s.host.contains(QLatin1Char('/')) || s.host.contains(QChar(0))) *error = tr("Enter a host name");
    else if (s.port < 1 || s.port > 65535) *error = tr("The port must be between 1 and 65535");
    else if (s.user.isEmpty()) *error = tr("Enter a user name");
    else if (s.root.isEmpty()) *error = tr("Enter the remote music folder");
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
    for (SftpSource &existing : m_sources) {
        if (existing.id == source.id) { existing = source; replaced = true; }
    }
    if (!replaced) m_sources.append(source);
    const QString password = fields.value(QStringLiteral("password")).toString();
    const QString passphrase = fields.value(QStringLiteral("passphrase")).toString();
    if (!source.useKey) {
        if (!password.isEmpty()) SourceStore::writeSecret(source.id, QStringLiteral("password"), password);
        SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), QString());
    } else {
        if (!passphrase.isEmpty()) SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), passphrase);
        else if (fields.value(QStringLiteral("clearPassphrase")).toBool()) SourceStore::writeSecret(source.id, QStringLiteral("passphrase"), QString());
        SourceStore::writeSecret(source.id, QStringLiteral("password"), QString());
    }
    SourceStore::saveSources(m_sources);
    emit sourcesChanged();
    rescan();
    return {};
}

void Library::removeSftpSource(const QString &id)
{
    if (scanning()) return;
    for (int i = 0; i < m_sources.size(); ++i) {
        if (m_sources.at(i).id != id) continue;
        m_sources.remove(i);
        SourceStore::saveSources(m_sources);
        SourceStore::removeSourceData(id);
        TrackCache cache(cacheFilePath());
        cache.removeSource(id);
        loadCachedRemoteTracks();
        mergeScan();
        emit scanChanged();
        emit sourcesChanged();
        return;
    }
}

void Library::testConnection(const QVariantMap &fields)
{
    if (m_test) return;
    QString error;
    const SftpSource source = sourceFromFields(fields, &error);
    if (!error.isEmpty()) { emit testFinished(false, error, QString(), false, false); return; }
    SshTarget target;
    target.host = source.host;
    target.port = source.port;
    target.user = source.user;
    target.useKey = source.useKey;
    if (source.useKey) {
        if (!SourceStore::hasKey(source.id)) { emit testFinished(false, tr("Import a private key file"), QString(), false, false); return; }
        target.keyPath = SourceStore::keyFilePath(source.id);
        const QString typed = fields.value(QStringLiteral("passphrase")).toString();
        target.passphrase = typed.isEmpty() ? SourceStore::readSecret(source.id, QStringLiteral("passphrase")) : typed;
    } else {
        const QString typed = fields.value(QStringLiteral("password")).toString();
        target.password = typed.isEmpty() ? SourceStore::readSecret(source.id, QStringLiteral("password")) : typed;
    }
    auto *test = new ConnectionTestThread(source, target);
    m_test = test;
    connect(test, &QThread::finished, this, [this, test] {
        m_test = nullptr;
        emit testChanged();
        emit testFinished(test->ok, test->message, test->fingerprint, test->needsTrust, test->changedKey);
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
    return qBound(0, m_settings.value(QStringLiteral("qualityPreset"), 1).toInt(), 2);
}

void Library::setQualityPreset(int preset)
{
    if (preset < 0 || preset > 2 || preset == qualityPreset()) return;
    m_settings.setValue(QStringLiteral("qualityPreset"), preset);
    emit qualityChanged();
}
