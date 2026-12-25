#include "sources.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

QString AppSettings::filePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/harbour-shellbeat.conf");
}

AppSettings::AppSettings() : QSettings(filePath(), QSettings::IniFormat) {}

namespace SourceStore {
namespace {
const QFile::Permissions ownerOnly = QFile::ReadOwner | QFile::WriteOwner;

QString privateSubdirectory(const QString &name)
{
    QDir dir(dataDirectory());
    dir.mkpath(name);
    const QString path = dir.filePath(name);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

QString hostKey(const QString &host, int port)
{
    return QString::fromLatin1(QString(host.toLower() + QLatin1Char(':') + QString::number(port)).toUtf8().toHex());
}

bool writePrivateFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    file.setPermissions(ownerOnly); // before any secret is written
    return file.write(data) == data.size();
}
}

QString dataDirectory()
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(path);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

bool isValidId(const QString &id)
{
    // Plain character checks: called from many threads, and a shared QRegExp is not thread-safe.
    if (id.size() != 36) return false;
    for (int i = 0; i < id.size(); ++i) {
        const ushort c = id.at(i).unicode();
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

QString newId() { return QUuid::createUuid().toString().mid(1, 36); }

QVector<SftpSource> loadSources()
{
    AppSettings settings;
    QVector<SftpSource> result;
    const int count = settings.beginReadArray(QStringLiteral("sftpSources"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        SftpSource s;
        s.id = settings.value(QStringLiteral("id")).toString();
        if (!isValidId(s.id)) continue;
        s.name = settings.value(QStringLiteral("name")).toString();
        s.host = settings.value(QStringLiteral("host")).toString();
        s.port = settings.value(QStringLiteral("port"), 22).toInt();
        s.user = settings.value(QStringLiteral("user")).toString();
        s.root = settings.value(QStringLiteral("root")).toString();
        s.useKey = settings.value(QStringLiteral("useKey")).toBool();
        s.scanMode = settings.value(QStringLiteral("scanMode")).toInt() == 1 ? 1 : 0;
        s.enabled = settings.value(QStringLiteral("enabled"), true).toBool(); // sources saved before 0.4.3 stay on
        s.altHost = settings.value(QStringLiteral("altHost")).toString();
        s.altPort = settings.value(QStringLiteral("altPort"), 0).toInt();
        result.append(s);
    }
    settings.endArray();
    return result;
}

void saveSources(const QVector<SftpSource> &sources)
{
    AppSettings settings;
    settings.remove(QStringLiteral("sftpSources"));
    settings.beginWriteArray(QStringLiteral("sftpSources"), sources.size());
    for (int i = 0; i < sources.size(); ++i) {
        settings.setArrayIndex(i);
        const SftpSource &s = sources.at(i);
        settings.setValue(QStringLiteral("id"), s.id);
        settings.setValue(QStringLiteral("name"), s.name);
        settings.setValue(QStringLiteral("host"), s.host);
        settings.setValue(QStringLiteral("port"), s.port);
        settings.setValue(QStringLiteral("user"), s.user);
        settings.setValue(QStringLiteral("root"), s.root);
        settings.setValue(QStringLiteral("useKey"), s.useKey);
        settings.setValue(QStringLiteral("scanMode"), s.scanMode);
        settings.setValue(QStringLiteral("enabled"), s.enabled);
        settings.setValue(QStringLiteral("altHost"), s.altHost);
        settings.setValue(QStringLiteral("altPort"), s.altPort);
    }
    settings.endArray();
    settings.sync();
}

bool findSource(const QString &id, SftpSource *source)
{
    for (const SftpSource &s : loadSources()) {
        if (s.id == id) { *source = s; return true; }
    }
    return false;
}

bool isSourceEnabled(const QString &id)
{
    SftpSource source;
    return findSource(id, &source) && source.enabled;
}

void setSourceEnabled(const QString &id, bool enabled)
{
    QVector<SftpSource> sources = loadSources();
    for (SftpSource &s : sources) {
        if (s.id == id) s.enabled = enabled;
    }
    saveSources(sources);
}

QStringList disabledFolders()
{
    return AppSettings().value(QStringLiteral("disabledLocalFolders")).toStringList();
}

void setFolderEnabled(const QString &path, bool enabled)
{
    AppSettings settings;
    QStringList off = settings.value(QStringLiteral("disabledLocalFolders")).toStringList();
    off.removeAll(path);
    if (!enabled) off.append(path);
    settings.setValue(QStringLiteral("disabledLocalFolders"), off);
    settings.sync();
}

void removeSourceData(const QString &id)
{
    if (!isValidId(id)) return;
    QFile::remove(keyFilePath(id));
    QFile::remove(QDir(privateSubdirectory(QStringLiteral("secrets"))).filePath(id + QStringLiteral(".password")));
    QFile::remove(QDir(privateSubdirectory(QStringLiteral("secrets"))).filePath(id + QStringLiteral(".passphrase")));
    AppSettings().remove(QStringLiteral("sourceStatus/") + id);
}

void removeOrphanKeys()
{
    QSet<QString> used;
    for (const SftpSource &s : loadSources()) used.insert(s.id);
    const QDir keys(privateSubdirectory(QStringLiteral("keys")));
    for (const QString &name : keys.entryList(QDir::Files)) {
        if (isValidId(name) && !used.contains(name)) QFile::remove(keys.filePath(name));
    }
}

QString readSecret(const QString &id, const QString &kind)
{
    if (!isValidId(id) || (kind != QLatin1String("password") && kind != QLatin1String("passphrase"))) return {};
    QFile file(QDir(privateSubdirectory(QStringLiteral("secrets"))).filePath(id + QLatin1Char('.') + kind));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool writeSecret(const QString &id, const QString &kind, const QString &value)
{
    if (!isValidId(id) || (kind != QLatin1String("password") && kind != QLatin1String("passphrase"))) return false;
    const QString path = QDir(privateSubdirectory(QStringLiteral("secrets"))).filePath(id + QLatin1Char('.') + kind);
    if (value.isEmpty()) { QFile::remove(path); return true; }
    return writePrivateFile(path, value.toUtf8());
}

QString keyFilePath(const QString &id)
{
    return isValidId(id) ? QDir(privateSubdirectory(QStringLiteral("keys"))).filePath(id) : QString();
}

bool hasKey(const QString &id) { return !keyFilePath(id).isEmpty() && QFile::exists(keyFilePath(id)); }

QString importKey(const QString &id, const QString &sourcePath)
{
    if (!isValidId(id)) return QStringLiteral("Invalid source");
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) return QStringLiteral("The file cannot be read");
    const QByteArray data = source.read(65537);
    if (data.size() > 65536) return QStringLiteral("The file is too large to be a private key");
    if (!data.contains("-----BEGIN") || !data.contains("PRIVATE KEY-----")) // check:allow-secret (format test, no key)
        return QStringLiteral("The file is not a PEM or OpenSSH private key");
    if (!writePrivateFile(keyFilePath(id), data)) return QStringLiteral("Cannot store the key");
    return {};
}

bool parseAddress(const QString &text, QString *host, int *port)
{
    const QString t = text.trimmed();
    QString h;
    QString portText;
    if (t.startsWith(QLatin1Char('['))) {
        const int close = t.indexOf(QLatin1Char(']'));
        if (close < 2) return false;
        h = t.mid(1, close - 1);
        const QString rest = t.mid(close + 1);
        if (!rest.isEmpty()) {
            if (!rest.startsWith(QLatin1Char(':'))) return false;
            portText = rest.mid(1);
            if (portText.isEmpty()) return false;
        }
    } else if (t.count(QLatin1Char(':')) == 1) {
        h = t.left(t.indexOf(QLatin1Char(':')));
        portText = t.mid(t.indexOf(QLatin1Char(':')) + 1);
        if (portText.isEmpty()) return false;
    } else {
        h = t; // a name, an IPv4 address or a bare IPv6 address
    }
    int number = 0;
    if (!portText.isEmpty()) {
        bool ok = false;
        number = portText.toInt(&ok);
        if (!ok || number < 1 || number > 65535) return false;
    }
    if (h.isEmpty() || h.contains(QLatin1Char('/')) || h.contains(QChar(0))) return false;
    for (const QChar ch : h) {
        if (ch.isSpace()) return false;
    }
    *host = h;
    *port = number;
    return true;
}

QString formatAddress(const QString &host, int port)
{
    const QString h = host.contains(QLatin1Char(':')) ? QLatin1Char('[') + host + QLatin1Char(']') : host;
    return port > 0 ? h + QLatin1Char(':') + QString::number(port) : (host.contains(QLatin1Char(':')) ? host : h);
}

SshTarget targetFor(const SftpSource &source)
{
    SshTarget target;
    target.host = source.host;
    target.port = source.port;
    target.user = source.user;
    target.useKey = source.useKey;
    if (source.useKey) {
        target.keyPath = keyFilePath(source.id);
        target.passphrase = readSecret(source.id, QStringLiteral("passphrase"));
    } else {
        target.password = readSecret(source.id, QStringLiteral("password"));
    }
    return target;
}

bool sourceChangeNeedsRescan(const SftpSource &previous, const SftpSource &next)
{
    const auto sameHost = [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) == 0; };
    if (!sameHost(previous.host, next.host) || previous.port != next.port || previous.user != next.user
        || previous.root != next.root || previous.scanMode != next.scanMode)
        return true;
    if (previous.hasAlternative() != next.hasAlternative()) return true;
    return next.hasAlternative() && (!sameHost(previous.altHost, next.altHost) || previous.alternativePort() != next.alternativePort());
}

QString trustedFingerprint(const QString &host, int port)
{
    return AppSettings().value(QStringLiteral("knownHosts/") + hostKey(host, port)).toString();
}

void trustFingerprint(const QString &host, int port, const QString &fingerprint)
{
    AppSettings settings;
    settings.setValue(QStringLiteral("knownHosts/") + hostKey(host, port), fingerprint);
    settings.sync();
}

void forgetFingerprint(const QString &host, int port)
{
    AppSettings settings;
    settings.remove(QStringLiteral("knownHosts/") + hostKey(host, port));
    settings.sync();
}
}
