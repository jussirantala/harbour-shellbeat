#pragma once

#include "localmusic.h"
#include "sftpscanner.h"
#include "sources.h"
#include "streamserver.h"

#include <QObject>
#include <QSettings>
#include <QThread>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>

// Scans local folders and SFTP sources off the UI thread.
class ScanThread : public QThread
{
    Q_OBJECT
public:
    ScanThread(const QStringList &folders, const QVector<SftpSource> &sources, const QString &cachePath)
        : m_folders(folders), m_sources(sources), m_cachePath(cachePath) {}
    void cancel() { m_cancel = true; }
    LocalScan local;
    QVector<SourceScanResult> remote;

signals:
    void sourceProgress(const QString &sourceId, const QString &text);

protected:
    void run() override;

private:
    const QStringList m_folders;
    const QVector<SftpSource> m_sources;
    const QString m_cachePath;
    std::atomic_bool m_cancel{false};
};

// Connection test for the Add/Edit server page.
class ConnectionTestThread : public QThread
{
    Q_OBJECT
public:
    ConnectionTestThread(const SftpSource &source, const SshTarget &target) : m_source(source), m_target(target) {}
    bool ok = false;
    bool needsTrust = false;
    bool changedKey = false;
    QString message;
    QString fingerprint;

protected:
    void run() override;

private:
    SftpSource m_source;
    SshTarget m_target;
};

class Library : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
    Q_PROPERTY(bool testing READ testing NOTIFY testChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY scanChanged)
    Q_PROPERTY(int sourceCount READ sourceCount NOTIFY sourcesChanged)
    Q_PROPERTY(int unavailableFolders READ unavailableFolders NOTIFY scanChanged)
    Q_PROPERTY(int qualityMode READ qualityMode WRITE setQualityMode NOTIFY qualityChanged)
    Q_PROPERTY(int qualityPreset READ qualityPreset WRITE setQualityPreset NOTIFY qualityChanged)

public:
    explicit Library(QObject *parent = nullptr);
    ~Library() override;
    bool scanning() const { return m_worker != nullptr; }
    bool testing() const { return m_test != nullptr; }
    int trackCount() const { return m_scan.tracks.size(); }
    int sourceCount() const { return m_folders.size() + m_sources.size(); }
    int unavailableFolders() const { return m_scan.unavailableFolders; }
    int qualityMode() const;
    void setQualityMode(int mode);
    int qualityPreset() const;
    void setQualityPreset(int preset);

    Q_INVOKABLE QVariantList subfolders(const QString &path) const;
    Q_INVOKABLE bool addFolder(const QString &path);
    Q_INVOKABLE void rescan();
    Q_INVOKABLE QUrl trackUrl(int row);
    // Browsing. filter is a case-insensitive substring of title, artist or album ("" = everything).
    // An empty name is the unknown artist/album.
    // Artists: {name, label, albums, tracks, cover}
    Q_INVOKABLE QVariantList artists(const QString &filter = QString()) const;
    // Albums of one artist: {artist, artistLabel, name, label, tracks, cover}
    Q_INVOKABLE QVariantList albums(const QString &artist) const;
    // All albums, filtered, same fields as albums()
    Q_INVOKABLE QVariantList allAlbums(const QString &filter = QString()) const;
    // Tracks of an album: {row, title, number, duration}
    Q_INVOKABLE QVariantList tracks(const QString &artist, const QString &album) const;
    // {title, artist, album, artistLabel, albumLabel, number, duration, format, source, cover}
    Q_INVOKABLE QVariantMap trackInfo(int row) const;
    Q_INVOKABLE QString coverFor(const QString &artist, const QString &album) const;

    // Sources page
    Q_INVOKABLE QVariantList localFolders() const;
    Q_INVOKABLE void removeFolder(const QString &path);
    // List of {id, name, host, port, user, root, useKey, scanMode, tracks, scanning, modeLabel, lastScan, error, progress}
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

signals:
    void scanChanged();
    void sourcesChanged();
    void qualityChanged();
    void testChanged();
    // ok: connection and folder worked; needsTrust: show fingerprint and ask; changedKey: refuse with a warning
    void testFinished(bool ok, const QString &message, const QString &fingerprint, bool needsTrust, bool changedKey);

private:
    QStringList allowedRoots() const;
    QString allowedFolder(const QString &path) const;
    QVariantMap albumSummary(const QString &artist, const QString &album, int tracks) const;
    QString coverUrl(int row) const;
    SftpSource sourceFromFields(const QVariantMap &fields, QString *error) const;
    QVariantMap sourceStatus(const SftpSource &source) const;
    void mergeScan();
    void loadCachedRemoteTracks();
    QSettings m_settings;
    QStringList m_folders;
    QVector<SftpSource> m_sources;
    LocalScan m_localScan;
    QVector<LocalTrack> m_remoteTracks;
    LocalScan m_scan; // local + remote tracks
    ScanThread *m_worker = nullptr;
    ConnectionTestThread *m_test = nullptr;
    QHash<QString, QString> m_progress; // source id -> progress text while scanning
    StreamServer m_stream;
};
