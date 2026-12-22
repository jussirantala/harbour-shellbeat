#include "sshclient.h"

#include <libssh2.h>
#include <libssh2_sftp.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr int sessionTimeoutMs = 30000;
constexpr int execIdleTimeoutMs = 120000;

bool libraryReady()
{
    static const bool ready = libssh2_init(0) == 0;
    return ready;
}

int connectSocket(const QString &host, int port, int timeoutMs, const std::atomic_bool &aborted, QString *error)
{
    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *list = nullptr;
    if (getaddrinfo(host.toUtf8().constData(), QByteArray::number(port).constData(), &hints, &list) != 0 || !list) {
        *error = QStringLiteral("Cannot resolve host name");
        return -1;
    }
    int result = -1;
    for (addrinfo *a = list; a && result < 0; a = a->ai_next) {
        const int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        const int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        bool connected = connect(fd, a->ai_addr, a->ai_addrlen) == 0;
        if (!connected && errno == EINPROGRESS) {
            // Wait in short slices so that an abort is noticed quickly.
            int waited = 0, ready = 0;
            pollfd p = {fd, POLLOUT, 0};
            while (waited < timeoutMs && !aborted.load()) {
                ready = poll(&p, 1, qMin(100, timeoutMs - waited));
                if (ready != 0) break;
                waited += 100;
            }
            int soError = 0;
            socklen_t length = sizeof soError;
            connected = ready == 1 && !aborted.load() && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soError, &length) == 0 && soError == 0;
        }
        if (connected) {
            fcntl(fd, F_SETFL, flags);
            result = fd;
        } else {
            ::close(fd);
        }
    }
    freeaddrinfo(list);
    if (result < 0) *error = QStringLiteral("Cannot connect to server");
    return result;
}

QString base64NoPadding(const unsigned char *bytes, int length)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(bytes), length).toBase64(QByteArray::OmitTrailingEquals));
}

QString sftpPath(const QString &path) { return path.isEmpty() ? QStringLiteral(".") : path; }
}

SshClient::SshClient() { libraryReady(); }

SshClient::~SshClient() { close(); }

QString SshClient::lastError(const char *what) const
{
    char *message = nullptr;
    int length = 0;
    if (m_session) libssh2_session_last_error(m_session, &message, &length, 0);
    // libssh2 messages describe protocol problems and never contain credentials.
    return QStringLiteral("%1: %2").arg(QString::fromLatin1(what), message ? QString::fromUtf8(message, length) : QStringLiteral("unknown error"));
}

void SshClient::close()
{
    if (m_sftp) { libssh2_sftp_shutdown(m_sftp); m_sftp = nullptr; }
    if (m_session) {
        libssh2_session_disconnect(m_session, "bye");
        libssh2_session_free(m_session);
        m_session = nullptr;
    }
    std::lock_guard<std::mutex> lock(m_socketMutex);
    if (m_socket >= 0) { ::close(m_socket); m_socket = -1; }
}

void SshClient::abort()
{
    m_aborted = true;
    std::lock_guard<std::mutex> lock(m_socketMutex);
    if (m_socket >= 0) ::shutdown(m_socket, SHUT_RDWR); // a handshake or login in progress fails at once
}

void SshClient::takeFrom(SshClient &other)
{
    close();
    std::lock_guard<std::mutex> lock(other.m_socketMutex);
    m_socket = other.m_socket;
    m_session = other.m_session;
    m_sftp = other.m_sftp;
    m_fingerprint = other.m_fingerprint;
    other.m_socket = -1;
    other.m_session = nullptr;
    other.m_sftp = nullptr;
    m_aborted = false;
}

SshClient::Status SshClient::open(const SshTarget &target, const QString &trustedFingerprint, QString *error)
{
    close();
    m_fingerprint.clear();
    if (!libraryReady()) { *error = QStringLiteral("SSH library initialisation failed"); return ProtocolError; }
    if (m_aborted) { *error = QStringLiteral("Cancelled"); return ConnectFailed; }
    const int socketFd = connectSocket(target.host, target.port, target.connectTimeoutMs, m_aborted, error);
    if (socketFd < 0) return ConnectFailed;
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        m_socket = socketFd;
    }
    if (m_aborted) { *error = QStringLiteral("Cancelled"); return ConnectFailed; }
    m_session = libssh2_session_init();
    if (!m_session) { *error = QStringLiteral("Cannot create SSH session"); return ProtocolError; }
    libssh2_session_set_timeout(m_session, sessionTimeoutMs);
    libssh2_session_set_blocking(m_session, 1);
    if (libssh2_session_handshake(m_session, m_socket) != 0) {
        *error = lastError("SSH handshake failed");
        return ConnectFailed;
    }
    const char *hash = libssh2_hostkey_hash(m_session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (!hash) { *error = QStringLiteral("Server sent no host key"); return ProtocolError; }
    m_fingerprint = QStringLiteral("SHA256:") + base64NoPadding(reinterpret_cast<const unsigned char *>(hash), 32);
    if (trustedFingerprint.isEmpty()) return HostKeyUnknown;
    if (m_fingerprint != trustedFingerprint) {
        *error = QStringLiteral("The host key has changed");
        return HostKeyMismatch;
    }
    const QByteArray user = target.user.toUtf8();
    int rc;
    if (target.useKey) {
        const QByteArray key = target.keyPath.toUtf8();
        const QByteArray passphrase = target.passphrase.toUtf8();
        rc = libssh2_userauth_publickey_fromfile_ex(m_session, user.constData(), user.size(), nullptr, key.constData(),
                                                    passphrase.isEmpty() ? nullptr : passphrase.constData());
    } else {
        const QByteArray password = target.password.toUtf8();
        rc = libssh2_userauth_password_ex(m_session, user.constData(), user.size(), password.constData(), password.size(), nullptr);
    }
    if (rc != 0) {
        *error = target.useKey ? QStringLiteral("Key authentication failed (wrong key, passphrase or user)")
                               : QStringLiteral("Password authentication failed");
        return AuthFailed;
    }
    return Ok;
}

bool SshClient::openSftp(QString *error)
{
    if (m_sftp) return true;
    m_sftp = libssh2_sftp_init(m_session);
    if (!m_sftp) { *error = lastError("SFTP unavailable"); return false; }
    return true;
}

bool SshClient::listDirectory(const QString &path, QVector<SftpEntry> *entries, QString *error)
{
    const QByteArray p = sftpPath(path).toUtf8();
    LIBSSH2_SFTP_HANDLE *dir = libssh2_sftp_opendir(m_sftp, p.constData());
    if (!dir) { *error = lastError("Cannot open folder"); return false; }
    bool ok = true;
    char name[1024];
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    for (;;) {
        const int rc = libssh2_sftp_readdir(dir, name, sizeof name, &attrs);
        if (rc == 0) break;
        if (rc < 0) { *error = lastError("Cannot read folder"); ok = false; break; }
        const QString entryName = QString::fromUtf8(name, rc);
        if (entryName == QLatin1String(".") || entryName == QLatin1String("..")) continue;
        SftpEntry entry;
        entry.name = entryName;
        entry.isDir = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(attrs.permissions);
        const bool regular = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISREG(attrs.permissions);
        if (!entry.isDir && !regular) continue; // symlinks and specials are not followed
        entry.size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(attrs.filesize) : 0;
        entry.mtime = (attrs.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) ? qint64(attrs.mtime) : 0;
        entries->append(entry);
    }
    libssh2_sftp_closedir(dir);
    return ok;
}

bool SshClient::statFile(const QString &path, SftpEntry *entry, QString *error)
{
    const QByteArray p = sftpPath(path).toUtf8();
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    if (libssh2_sftp_stat_ex(m_sftp, p.constData(), p.size(), LIBSSH2_SFTP_STAT, &attrs) != 0) {
        *error = lastError("Cannot stat");
        return false;
    }
    entry->isDir = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(attrs.permissions);
    entry->size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(attrs.filesize) : 0;
    entry->mtime = (attrs.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) ? qint64(attrs.mtime) : 0;
    return true;
}

bool SshClient::openFile(const QString &path, File *file, QString *error)
{
    file->close();
    const QByteArray p = path.toUtf8();
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    if (libssh2_sftp_stat_ex(m_sftp, p.constData(), p.size(), LIBSSH2_SFTP_STAT, &attrs) != 0 || !(attrs.flags & LIBSSH2_SFTP_ATTR_SIZE)) {
        *error = lastError("Cannot stat file");
        return false;
    }
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open_ex(m_sftp, p.constData(), p.size(), LIBSSH2_FXF_READ, 0, LIBSSH2_SFTP_OPENFILE);
    if (!handle) { *error = lastError("Cannot open file"); return false; }
    file->m_client = this;
    file->m_handle = handle;
    file->m_size = qint64(attrs.filesize);
    file->m_position = 0;
    return true;
}

SshClient::File::~File() { close(); }

void SshClient::File::close()
{
    if (m_handle) libssh2_sftp_close(m_handle);
    m_handle = nullptr;
    m_client = nullptr;
    m_position = -1;
}

qint64 SshClient::File::readAt(qint64 offset, char *buffer, qint64 length)
{
    if (!m_handle || offset < 0) return -1;
    if (offset >= m_size) return 0;
    if (offset != m_position) libssh2_sftp_seek64(m_handle, libssh2_uint64_t(offset));
    m_position = -1;
    qint64 total = 0;
    while (total < length) {
        const ssize_t rc = libssh2_sftp_read(m_handle, buffer + total, size_t(qMin<qint64>(length - total, 256 * 1024)));
        if (rc < 0) return total > 0 ? total : -1;
        if (rc == 0) break;
        total += rc;
    }
    m_position = offset + total;
    return total;
}

bool SshClient::exec(const QByteArray &command, const QByteArray &stdinData,
                     const std::function<void(const QByteArray &)> &onOutput, int *exitStatus, QString *error,
                     const std::atomic_bool *cancel, const std::atomic_bool *stop)
{
    LIBSSH2_CHANNEL *channel = libssh2_channel_open_session(m_session);
    if (!channel) { *error = lastError("Cannot open channel"); return false; }
    if (libssh2_channel_exec(channel, command.constData()) != 0) {
        *error = lastError("Cannot run command");
        libssh2_channel_free(channel);
        return false;
    }
    libssh2_session_set_blocking(m_session, 0);
    qint64 sent = 0;
    bool eofSent = false;
    bool ok = true;
    int idleMs = 0;
    char buffer[32768];
    for (;;) {
        if ((cancel && cancel->load()) || (stop && stop->load())) { ok = false; *error = QStringLiteral("Cancelled"); break; }
        bool progress = false;
        if (sent < stdinData.size()) {
            const ssize_t rc = libssh2_channel_write(channel, stdinData.constData() + sent, size_t(qMin<qint64>(stdinData.size() - sent, 32768)));
            if (rc > 0) { sent += rc; progress = true; }
            else if (rc < 0 && rc != LIBSSH2_ERROR_EAGAIN) { ok = false; *error = lastError("Cannot send to command"); break; }
        } else if (!eofSent) {
            const int rc = libssh2_channel_send_eof(channel);
            if (rc == 0) { eofSent = true; progress = true; }
            else if (rc != LIBSSH2_ERROR_EAGAIN) { ok = false; *error = lastError("Cannot close command input"); break; }
        }
        const ssize_t got = libssh2_channel_read(channel, buffer, sizeof buffer);
        if (got > 0) { onOutput(QByteArray(buffer, int(got))); progress = true; }
        else if (got < 0 && got != LIBSSH2_ERROR_EAGAIN) { ok = false; *error = lastError("Cannot read command output"); break; }
        const ssize_t errGot = libssh2_channel_read_stderr(channel, buffer, sizeof buffer);
        if (errGot > 0) progress = true; // stderr is drained and discarded
        if (got == 0 && libssh2_channel_eof(channel) && eofSent) break;
        if (!progress) {
            const int directions = libssh2_session_block_directions(m_session);
            pollfd p = {m_socket, short(((directions & LIBSSH2_SESSION_BLOCK_INBOUND) ? POLLIN : 0) | ((directions & LIBSSH2_SESSION_BLOCK_OUTBOUND) ? POLLOUT : 0)), 0};
            if (!p.events) p.events = POLLIN;
            poll(&p, 1, 500);
            idleMs += 500;
            if (idleMs >= execIdleTimeoutMs) { ok = false; *error = QStringLiteral("Command timed out"); break; }
        } else {
            idleMs = 0;
        }
    }
    int status = -1;
    if (ok) {
        int rc;
        while ((rc = libssh2_channel_close(channel)) == LIBSSH2_ERROR_EAGAIN) {
            pollfd p = {m_socket, POLLIN, 0};
            poll(&p, 1, 200);
        }
        status = libssh2_channel_get_exit_status(channel);
    }
    libssh2_session_set_blocking(m_session, 1);
    libssh2_channel_free(channel);
    if (exitStatus) *exitStatus = status;
    return ok;
}

RemoteFileDevice::RemoteFileDevice(SshClient::File *file, QObject *parent) : QIODevice(parent), m_file(file)
{
    open(QIODevice::ReadOnly);
}

bool RemoteFileDevice::seek(qint64 pos)
{
    if (pos < 0 || pos > m_file->size()) return false;
    return QIODevice::seek(pos);
}

qint64 RemoteFileDevice::readData(char *data, qint64 maxSize)
{
    qint64 done = 0;
    while (done < maxSize) {
        const qint64 at = pos() + done;
        if (at >= m_file->size()) break;
        const qint64 want = qMin(maxSize - done, m_file->size() - at);
        if (want >= blockSize) { // large reads bypass the cache
            const qint64 got = m_file->readAt(at, data + done, want);
            if (got <= 0) return done > 0 ? done : -1;
            m_transferred += got;
            done += got;
            continue;
        }
        if (m_blockStart < 0 || at < m_blockStart || at >= m_blockStart + m_block.size()) {
            const qint64 start = at;
            const qint64 length = qMin<qint64>(blockSize, m_file->size() - start);
            m_block.resize(int(length));
            const qint64 got = m_file->readAt(start, m_block.data(), length);
            if (got <= 0) return done > 0 ? done : -1;
            m_block.resize(int(got));
            m_blockStart = start;
            m_transferred += got;
        }
        const qint64 offset = at - m_blockStart;
        const qint64 n = qMin<qint64>(want, m_block.size() - offset);
        memcpy(data + done, m_block.constData() + offset, size_t(n));
        done += n;
    }
    return done;
}
