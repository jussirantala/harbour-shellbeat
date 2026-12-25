#pragma once

#include "sshclient.h"

#include <QSettings>
#include <QString>
#include <QVector>

struct SftpSource {
    QString id; // UUID, also used for private file names
    QString name;
    QString host;
    int port = 22;
    QString user;
    QString root; // remote music folder
    bool useKey = false;
    int scanMode = 0; // 0 automatic (server ffprobe, SFTP fallback), 1 SFTP only
    bool enabled = true; // off: hidden from the library, never contacted; the cached index is kept
    QString altHost;     // optional second address of the same server (for example the VPN address); empty: none
    int altPort = 0;     // 0: the main port

    bool hasAlternative() const { return !altHost.isEmpty(); }
    int alternativePort() const { return altPort > 0 ? altPort : port; }
};

// Persistent source configuration, trusted host keys and credentials.
// Credentials: TODO move to Sailfish Secrets (libsailfishsecrets). Until then the password, passphrase and key
// copy live in the app's private data directory with mode 0600 (directory 0700); they are never logged.
// All functions create their own QSettings/QFile objects and may be called from any thread.
// QSettings stored in <AppConfigLocation>/harbour-shellbeat.conf, the only config location the Sailjail sandbox
// permits (the default ~/.config/<org>/<app>.conf is outside it and is silently not persisted).
class AppSettings : public QSettings {
public:
    AppSettings();
    static QString filePath();
};

namespace SourceStore {
QString dataDirectory();
bool isValidId(const QString &id);
QString newId();

QVector<SftpSource> loadSources();
void saveSources(const QVector<SftpSource> &sources);
bool findSource(const QString &id, SftpSource *source);
// Per-source on/off. Sources and folders are on unless switched off; an unknown id counts as off.
bool isSourceEnabled(const QString &id);
void setSourceEnabled(const QString &id, bool enabled);
QStringList disabledFolders(); // local folders that are switched off
void setFolderEnabled(const QString &path, bool enabled);
void removeSourceData(const QString &id); // secrets, key copy, cache status
void removeOrphanKeys(); // deletes keys/<uuid> files that no saved source references

QString readSecret(const QString &id, const QString &kind); // kind: "password" or "passphrase"
bool writeSecret(const QString &id, const QString &kind, const QString &value); // empty value removes
QString keyFilePath(const QString &id);
bool hasKey(const QString &id);
// Copies a private key chosen by the user into the private directory (0600). Returns an error text or an empty string.
QString importKey(const QString &id, const QString &sourcePath);

// Splits "host" or "host:port" (IPv6 as "[::1]" or "[::1]:2222"; a bare IPv6 address has no port). The port is 0 when
// absent. Returns false for text that is not an address.
bool parseAddress(const QString &text, QString *host, int *port);
QString formatAddress(const QString &host, int port); // the inverse; port 0 gives just the host

SshTarget targetFor(const SftpSource &source);

// Whether saving an edited source changes which files are found or how they are read (so the source has to be scanned
// again): the server address (host, port, alternative address; host names compare without case), the user, the music folder and the scan mode.
// The name and the login method (password, key, passphrase) do not; those only matter to the next connection.
// enabled is not compared: editing a source never switches it on or off.
bool sourceChangeNeedsRescan(const SftpSource &previous, const SftpSource &next);

QString trustedFingerprint(const QString &host, int port);
void trustFingerprint(const QString &host, int port, const QString &fingerprint);
void forgetFingerprint(const QString &host, int port); // drops the pinned key of host:port
}
