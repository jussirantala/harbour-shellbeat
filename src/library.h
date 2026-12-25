#pragma once

#include "localmusic.h"
#include "lyricslookup.h"
#include "playlists.h"
#include "queuestate.h"
#include "sftpscanner.h"
#include "sources.h"
#include "streamserver.h"

#include <QObject>
#include <QSet>
#include <QThread>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>

class LibraryIndexThread;
class TrackDownloadThread;

// Scans local folders and SFTP sources off the UI thread.
class ScanThread : public QThread
{
    Q_OBJECT
public:
    // folders: the local folders to read now; configuredFolders: all local folders of the library (the cache keeps the
    // rows of folders that are off or unavailable). useLocalCache: reuse cached tags of unchanged local files.
    // readLocal false: the local folders are not read and local keeps previousLocal (a scan of servers only).
    ScanThread(const QStringList &folders, const QStringList &configuredFolders, const QVector<SftpSource> &sources,
               const QVector<SftpSource> &servers, const QString &cachePath,
               const LocalScan &previousLocal, const QStringList &disabledFolders, bool useLocalCache, bool readLocal = true)
        : m_folders(folders), m_configuredFolders(configuredFolders), m_sources(sources), m_servers(servers),
          m_cachePath(cachePath), m_previousLocal(previousLocal), m_disabledFolders(disabledFolders),
          m_useLocalCache(useLocalCache), m_readLocal(readLocal) {}
    void cancel() { m_cancel = true; }
    LocalScan local;
    QVector<LocalTrack> cachedRemote;
    struct SourceStatus {
        QString id;
        QString error;
        SourceScanResult::Mode mode;
        int tracks;
        qint64 tagBytesRead;
        bool updateStats;
    };
    QVector<SourceStatus> remote;

signals:
    void sourceProgress(const QString &sourceId, const QString &text);

protected:
    void run() override;

private:
    const QStringList m_folders;
    const QStringList m_configuredFolders;
    const QVector<SftpSource> m_sources;
    const QVector<SftpSource> m_servers;
    const QString m_cachePath;
    const LocalScan m_previousLocal;
    const QStringList m_disabledFolders;
    const bool m_useLocalCache;
    const bool m_readLocal;
    void readLocalFolders(TrackCache &cache);
    std::atomic_bool m_cancel{false};
};

// Connection test for the Add/Edit server page.
class ConnectionTestThread : public QThread
{
    Q_OBJECT
public:
    ConnectionTestThread(const SftpSource &source, const SshTarget &target) : m_source(source), m_target(target) {}
    void cancel() { m_cancel = true; }
    bool ok = false;
    bool needsTrust = false;
    bool changedKey = false;
    QString message;
    QString fingerprint;
    // The alternative address, tested on its own when the source has one.
    bool alternativeTested = false;
    bool alternativeOk = false;
    bool alternativeMismatch = false; // it presents another host key than the main address
    QString alternativeMessage;
    QString alternativeFingerprint;   // the key it presented, for a mismatch
    QString mainFingerprint;          // the key pinned for the main address

protected:
    void run() override;

private:
    void testMain();
    void testAlternative();
    SftpSource m_source;
    SshTarget m_target;
    std::atomic_bool m_cancel{false};
};

// Asks one SFTP server over SSH whether ffmpeg with the libopus encoder (Data saver) or, with mp3 set, the libmp3lame
// encoder (Download as MP3) is available.
class EncoderCheckThread : public QThread
{
    Q_OBJECT
public:
    explicit EncoderCheckThread(const SftpSource &source, bool mp3 = false) : source(source), mp3(mp3) {}
    void cancel() { m_cancel = true; }
    const SftpSource source;
    const bool mp3;
    int state = 0; // Library::EncoderState
    QString detail; // why the encoder is not available

protected:
    void run() override;

private:
    std::atomic_bool m_cancel{false};
};

class Library : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadChanged)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadFileName READ downloadFileName NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadError READ downloadError NOTIFY downloadChanged)
    Q_PROPERTY(bool downloadAsMp3 READ downloadAsMp3 NOTIFY downloadChanged)
    Q_PROPERTY(bool testing READ testing NOTIFY testChanged)
    Q_PROPERTY(bool hideDuplicates READ hideDuplicates WRITE setHideDuplicates NOTIFY scanChanged)
    Q_PROPERTY(int duplicatesHidden READ duplicatesHidden NOTIFY scanChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY libraryChanged)
    Q_PROPERTY(bool indexingScan READ indexingScan NOTIFY scanChanged)
    Q_PROPERTY(int sourceCount READ sourceCount NOTIFY sourcesChanged)
    Q_PROPERTY(int activeSourceCount READ activeSourceCount NOTIFY sourcesChanged) // sources that are switched on
    Q_PROPERTY(int unavailableFolders READ unavailableFolders NOTIFY scanChanged)
    Q_PROPERTY(int qualityMode READ qualityMode WRITE setQualityMode NOTIFY qualityChanged)
    Q_PROPERTY(int qualityPreset READ qualityPreset WRITE setQualityPreset NOTIFY qualityChanged)
    // Opt-in online features, all off by default.
    Q_PROPERTY(bool nowPlayingLyrics READ nowPlayingLyrics WRITE setNowPlayingLyrics NOTIFY nowPlayingLyricsChanged)
    Q_PROPERTY(bool onlineCovers READ onlineCovers WRITE setOnlineCovers NOTIFY onlineChanged)
    Q_PROPERTY(bool onlineLyrics READ onlineLyrics WRITE setOnlineLyrics NOTIFY onlineChanged)
    Q_PROPERTY(bool onlineTabs READ onlineTabs WRITE setOnlineTabs NOTIFY onlineChanged)

public:
    // Per-session result of the ffmpeg/libopus check of an SFTP source.
    enum EncoderState { EncoderUnknown, EncoderChecking, EncoderAvailable, EncoderMissing, EncoderFailed };
    explicit Library(QObject *parent = nullptr);
    ~Library() override;
    bool scanning() const { return m_worker != nullptr || indexingScan(); }
    bool indexingScan() const { return m_finishingScan; }
    bool testing() const { return m_test != nullptr; }
    int trackCount() const { return m_scan.tracks.size(); }
    int duplicatesHidden() const { return m_enabledTrackCount - trackCount(); }
    bool hideDuplicates() const;
    void setHideDuplicates(bool hide);
    int sourceCount() const { return m_folders.size() + m_sources.size(); }
    int activeSourceCount() const;
    int unavailableFolders() const { return m_scan.unavailableFolders; }
    int qualityMode() const;
    void setQualityMode(int mode);
    int qualityPreset() const;
    void setQualityPreset(int preset);
    bool nowPlayingLyrics() const;
    void setNowPlayingLyrics(bool show);
    bool onlineCovers() const;
    void setOnlineCovers(bool on);
    bool onlineLyrics() const;
    void setOnlineLyrics(bool on);
    bool onlineTabs() const;
    void setOnlineTabs(bool on);

    Q_INVOKABLE QVariantList subfolders(const QString &path) const;
    Q_INVOKABLE bool addFolder(const QString &path);
    Q_INVOKABLE void rescan();
    Q_INVOKABLE QUrl trackUrl(int row);
    // Browsing. filter is a case-insensitive substring of title, artist or album ("" = everything).
    // An empty artist name is the unknown artist.
    // Artists: {name, label, albums, tracks, cover}
    Q_INVOKABLE QVariantList artists(const QString &filter = QString()) const;
    // Albums of one artist: {albumKey, artistLabel, label, tracks, year, cover}
    Q_INVOKABLE QVariantList albums(const QString &artist) const;
    // All albums, filtered, same fields as albums()
    Q_INVOKABLE QVariantList allAlbums(const QString &filter = QString()) const;
    Q_INVOKABLE int albumYear(const QString &albumKey) const;
    // Tracks of an album: {row, source, path, title, artist, number, duration}. Tracks are identified by source + path
    // ("track reference"); rows change when the library is rescanned.
    Q_INVOKABLE QVariantList tracks(const QString &albumKey) const;
    // Track references {source, path, title, artist, duration} of an album / of all albums of an artist, in play order.
    Q_INVOKABLE QVariantList albumItems(const QString &albumKey) const;
    Q_INVOKABLE QVariantList artistItems(const QString &artist) const;
    // Every available track as track references, in one pass (the cover's shuffle-all action).
    Q_INVOKABLE QVariantList allItems() const;
    Q_INVOKABLE QVariantList downloadFolders(const QString &path) const;
    Q_INVOKABLE bool canDownloadTrack(const QString &source, const QString &path) const;
    // The ways to download a track: {originalLabel, originalFileName, mp3, mp3Label, mp3FileName, checking}. mp3 is true
    // only for a track of a switched-on SFTP server whose ffmpeg has the MP3 encoder (checkMp3Encoder) and whose original
    // is not an MP3 already; checking is true while that is still unknown. Labels e.g. "Original (FLAC, 1,411 kbps)"
    // and "MP3 (320 kbps)"; mp3FileName is the original's name with .mp3. Emits downloadOptionsChanged(source).
    Q_INVOKABLE QVariantMap downloadOptions(const QString &source, const QString &path) const;
    Q_INVOKABLE void checkMp3Encoder(const QString &source);
    // Empty means started; otherwise an error to display without leaving the picker. asMp3 saves a server-side MP3
    // conversion instead of the original (only when downloadOptions says so).
    Q_INVOKABLE QString downloadTrack(const QString &source, const QString &path, const QString &folder, bool asMp3 = false);
    Q_INVOKABLE void cancelDownload();
    bool downloading() const { return m_download != nullptr; }
    double downloadProgress() const { return m_downloadProgress; }
    QString downloadFileName() const { return m_downloadFileName; }
    QString downloadError() const { return m_downloadError; }
    bool downloadAsMp3() const { return m_downloadAsMp3; }
    Q_INVOKABLE bool isAvailable(const QString &source, const QString &path) const;
    // True when the track belongs to a server or local folder that is switched off (Sources). Such tracks are hidden from
    // the queue and playlists but stay stored there. A removed source, or a track outside every folder, is not "off".
    Q_INVOKABLE bool isSwitchedOff(const QString &source, const QString &path) const;
    Q_INVOKABLE QUrl urlFor(const QString &source, const QString &path);
    // Read-ahead state of the playing remote track for the buffering indicator: active, underrun (the player has
    // been waiting for data), complete, ahead and reserve (bytes buffered / needed to resume).
    Q_INVOKABLE QVariantMap streamState() const;
    // Cancels the running read-ahead download or transcode (Stop, a local track, an empty queue).
    Q_INVOKABLE void stopStreaming();
    // How to play a track of this source under the current quality settings: {mode, kbps, label, sourceName, reason}.
    // mode: "original" (local track, Original mode, or the user accepted the original for this session),
    // "transcode" (Data saver with a working encoder: use transcodedUrl with kbps; label e.g. "Opus 96 kbps · Data saver"),
    // "check" (encoder not checked yet: call checkEncoder and wait for encoderChanged), "ask" (no encoder; reason says why;
    // never fall back to the original without allowOriginal).
    Q_INVOKABLE QVariantMap playbackPlan(const QString &source, const QString &path) const;
    Q_INVOKABLE QUrl transcodedUrl(const QString &source, const QString &path, int kbps, double startSeconds);
    Q_INVOKABLE void checkEncoder(const QString &source);
    Q_INVOKABLE void allowOriginal(const QString &source); // for the rest of this session
    // Like trackInfo for a reference; empty map when the track is not in the library.
    Q_INVOKABLE QVariantMap infoFor(const QString &source, const QString &path) const;

    // Queue persistence (private data directory). items: track references.
    Q_INVOKABLE void saveQueue(const QVariantList &items, int index, qint64 positionMs, bool shuffle, int repeat);
    // {items, index, position, shuffle, repeat}
    // Small write for changes that do not touch the list (position, current item, shuffle, repeat). `count` must be
    // the item count of the last saveQueue; loadQueue ignores a mismatching file.
    Q_INVOKABLE void saveQueuePosition(int count, int index, qint64 positionMs, bool shuffle, int repeat);
    Q_INVOKABLE QVariantMap loadQueue() const;
    // Index to play after `current` (see advanceIndex): step +1/-1, repeat 0 off / 1 all / 2 one; -1 = stop.
    Q_INVOKABLE int advance(const QVariantList &items, int current, int step, int repeat, bool userInitiated) const;
    // Permutations for shuffling the queue and for restoring the original order (see shuffleOrder / unshuffleOrder).
    Q_INVOKABLE QVariantList shufflePermutation(int count, int keep) const;
    Q_INVOKABLE QVariantList unshufflePermutation(const QVariantList &originalPositions) const;

    // Playlists. Entries are {position, source, path, title, artist, duration, available}. `position` is the stored position
    // (what movePlaylistEntry and removeFromPlaylist take); entries of switched-off sources are not listed, so the
    // positions of the listed entries can have gaps.
    // playlists() returns {id, name, count} with the count of listed entries, and leaves out a playlist whose entries all
    // come from switched-off sources. An empty playlist is always listed.
    Q_INVOKABLE QVariantList playlists() const;
    Q_INVOKABLE double createPlaylist(const QString &name); // id or -1
    Q_INVOKABLE bool renamePlaylist(double id, const QString &name);
    Q_INVOKABLE bool deletePlaylist(double id);
    Q_INVOKABLE QString playlistName(double id) const;
    Q_INVOKABLE QVariantList playlistEntries(double id) const;
    Q_INVOKABLE bool addToPlaylist(double id, const QVariantList &items);
    Q_INVOKABLE bool removeFromPlaylist(double id, int position);
    Q_INVOKABLE bool movePlaylistEntry(double id, int from, int to);
    // Writes ~/Documents/Shellbeat/<name>.m3u8; returns {ok, path} or {ok:false, error}.
    Q_INVOKABLE QVariantMap exportPlaylist(double id);

    // Lyrics of a track; the answer arrives with lyricsReady: {found, synced, origin, sidecarExtension, lines:[{t, text}], plain, askedOnline}
    Q_INVOKABLE void requestLyrics(const QString &source, const QString &path);
    // {title, artist, album, artistLabel, albumLabel, number, duration, format, bitrate (bits per second, 0 = unknown), source, cover}
    Q_INVOKABLE QVariantMap trackInfo(int row) const;
    // Cached cover file for a cover URL as a file:// URL (empty if the cover has not been loaded yet); for MPRIS.
    Q_INVOKABLE QString coverFileUrl(const QString &coverUrl) const;
    Q_INVOKABLE QString coverFor(const QString &albumKey) const;

    // Sources page
    Q_INVOKABLE QVariantList localFolders() const;
    Q_INVOKABLE void removeFolder(const QString &path);
    // Per-source on/off. Off hides the source's tracks everywhere and stops all scanning and connecting for it; the cached
    // index stays, so switching on again is instant. Queue and playlist entries of an off source stay but are unavailable.
    Q_INVOKABLE void setFolderEnabled(const QString &path, bool enabled);
    Q_INVOKABLE void setSourceEnabled(const QString &id, bool enabled);
    // List of {id, name, host, port, user, root, useKey, scanMode, enabled, tracks, scanning, modeLabel, lastScan, error, progress,
    // encoderState (Library::EncoderState), encoderDetail}
    Q_INVOKABLE QVariantList sftpSources() const;
    // Values for the Add/Edit page; an empty id creates a fresh id.
    Q_INVOKABLE QVariantMap sourceDraft(const QString &id) const;
    Q_INVOKABLE bool hasKey(const QString &id) const;
    Q_INVOKABLE bool hasSecret(const QString &id, const QString &kind) const;
    // Returns an error text, empty on success.
    Q_INVOKABLE QString importKey(const QString &id, const QString &path);
    // fields: id, name, host, port, user, root, useKey, scanMode, password, passphrase (empty keeps the stored secret)
    Q_INVOKABLE QString saveSftpSource(const QVariantMap &fields);
    Q_INVOKABLE void removeSftpSource(const QString &id);
    Q_INVOKABLE void testConnection(const QVariantMap &fields);
    Q_INVOKABLE void trustHost(const QString &host, int port, const QString &fingerprint);
    // The pinned host key of host:port (empty when none). Shown next to the new one when a key has changed.
    Q_INVOKABLE QString trustedHostKey(const QString &host, int port) const;
    // Pins a new key for a host whose key changed. Same checks as trustHost; separate so the UI makes the user confirm.
    Q_INVOKABLE void replaceTrustedHost(const QString &host, int port, const QString &fingerprint);

signals:
    void scanChanged();
    void downloadChanged();
    void downloadOptionsChanged(const QString &source);
    void sourcesChanged();
    void sourceProgressChanged();
    void sourceAddressChanged(const QString &sourceId);
    void libraryChanged();
    void qualityChanged();
    void nowPlayingLyricsChanged();
    void encoderChanged(const QString &source);
    void testChanged();
    void onlineChanged();
    void playlistsChanged();
    void lyricsReady(const QString &source, const QString &path, const QVariantMap &result);
    // ok: connection and folder worked; needsTrust: show fingerprint and ask; changedKey: refuse with a warning
    void testFinished(bool ok, const QString &message, const QString &fingerprint, bool needsTrust, bool changedKey,
                      const QString &testedHost, int testedPort);
    // The alternative address of the tested server: its own result. mismatch: it presents another key than the main address.
    void alternativeTestFinished(bool ok, const QString &message, const QString &presentedFingerprint,
                                 const QString &mainFingerprint, bool mismatch);

private:
    QStringList allowedRoots() const;
    QString allowedFolder(const QString &path) const;
    QStringList downloadRoots() const;
    QString coverUrl(int row) const;
    QVariantMap itemFor(int row) const;
    int rowFor(const QString &source, const QString &path) const;
    PlaylistStore *playlistStore() const;
    bool anySwitchedOff() const;
    QVariantList playlistEntriesOf(double id, bool includeSwitchedOff) const;
    QString exportDirectory() const;
    SftpSource sourceFromFields(const QVariantMap &fields, QString *error) const;
    QVariantMap sourceStatus(const SftpSource &source) const;
    void mergeScan();
    void startIndex();
    void updateIndex();
    // Reads the local folders (readLocal) and/or the servers that are switched on (readServers); onlyServer, when not
    // empty, limits the servers to that one. What is not read keeps its cached rows.
    void startScan(bool readLocal, bool readServers, const QString &onlyServer = QString());
    bool sourceIndexed(const QString &id) const; // the library holds rows of the source
    bool folderEnabled(const QString &path) const { return !m_disabledFolders.contains(path); }
    void loadCachedRemoteTracks();
    void loadCachedLocalTracks();
    void applyPendingRemovals();
    void forgetUnusedPin(const QString &host, int port); // drops the pinned key when no server uses host:port any more
    AppSettings m_settings;
    QStringList m_folders;
    QStringList m_disabledFolders;
    int m_enabledTrackCount = 0; // tracks of enabled sources before duplicate hiding
    QVector<SftpSource> m_sources;
    LocalScan m_localScan;
    bool m_localCacheValid = false; // the cached local rows were written by this version of the tag reader
    QVector<LocalTrack> m_remoteTracks;
    LocalScan m_scan; // local + remote tracks
    AlbumIndex m_albumIndex;
    QVariantList m_artists;
    QVariantList m_albums;
    ScanThread *m_worker = nullptr;
    LibraryIndexThread *m_indexWorker = nullptr;
    quint64 m_indexRevision = 0;
    bool m_finishingScan = false;
    // Removals the user confirmed while a scan or an index update was running; applied when it ends.
    QStringList m_pendingFolderRemovals;
    QStringList m_pendingSourceRemovals;
    TrackDownloadThread *m_download = nullptr;
    double m_downloadProgress = -1;
    QString m_downloadFileName;
    QString m_downloadError;
    bool m_downloadAsMp3 = false;
    ConnectionTestThread *m_test = nullptr;
    QHash<QString, QString> m_progress; // source id -> progress text while scanning
    QSet<QString> m_scanningSources; // servers the current scan reads (or waits to read)
    StreamServer m_stream;
    QHash<QString, int> m_rowByRef; // source + '\x1f' + path -> row in m_scan
    mutable std::unique_ptr<PlaylistStore> m_playlists;
    QList<LyricsThread *> m_lyricsThreads;
    struct EncoderInfo {
        int state = EncoderUnknown;
        QString detail;
        qint64 checkedAtMs = 0; // when the last check ended; a failed check (network) is retried after a while
    };
public:
    static constexpr qint64 encoderRetryMs = 30000;
private:
    QHash<QString, EncoderInfo> m_encoders; // source id -> check result, this session only
    QHash<QString, EncoderInfo> m_mp3Encoders; // source id -> libmp3lame check result, this session only
    void startEncoderCheck(const QString &source, bool mp3);
    QSet<QString> m_originalAllowed; // source ids for which the user accepted the original quality
    QList<EncoderCheckThread *> m_encoderThreads;
};
