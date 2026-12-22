#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>
#include <mutex>

struct _LIBSSH2_SESSION;
struct _LIBSSH2_SFTP;
struct _LIBSSH2_SFTP_HANDLE;

struct SshTarget {
    QString host;
    int port = 22;
    QString user;
    bool useKey = false;
    QString password;   // password auth
    QString keyPath;    // private key file (key auth)
    QString passphrase; // optional key passphrase
    int connectTimeoutMs = 15000; // time allowed to open the TCP connection
};

struct SftpEntry {
    QString name;
    bool isDir = false;
    qint64 size = 0;
    qint64 mtime = 0;
};

// One SSH session with an optional SFTP subsystem. Blocking API; use from one thread at a time.
// Secrets are only handed to libssh2 and never logged or put into error strings.
class SshClient
{
public:
    enum Status { Ok, ConnectFailed, HostKeyUnknown, HostKeyMismatch, AuthFailed, ProtocolError };

    SshClient();
    ~SshClient();
    SshClient(const SshClient &) = delete;
    SshClient &operator=(const SshClient &) = delete;

    // Connects, checks the host key, then authenticates. The credentials are sent only after the host key
    // matched trustedFingerprint ("SHA256:<base64>"); with an empty trustedFingerprint nothing is sent and
    // HostKeyUnknown is returned with hostKeyFingerprint() filled in.
    Status open(const SshTarget &target, const QString &trustedFingerprint, QString *error);
    void close();
    QString hostKeyFingerprint() const { return m_fingerprint; }
    // Ends an open() running on another thread as soon as possible (it then fails) and keeps later opens from starting.
    void abort();
    // Moves the connection of another client here (the other one is left closed).
    void takeFrom(SshClient &other);
    // For a client that did not connect: remember the fingerprint reported by another attempt.
    void rememberFingerprint(const QString &fingerprint) { m_fingerprint = fingerprint; }

    bool openSftp(QString *error);
    bool listDirectory(const QString &path, QVector<SftpEntry> *entries, QString *error);
    bool statFile(const QString &path, SftpEntry *entry, QString *error);
    // Reads up to length bytes at offset from an SFTP file; returns bytes read (0 at end), -1 on error.
    class File {
    public:
        File() = default;
        ~File();
        File(const File &) = delete;
        File &operator=(const File &) = delete;
        bool isOpen() const { return m_handle != nullptr; }
        qint64 size() const { return m_size; }
        qint64 readAt(qint64 offset, char *buffer, qint64 length);
        void close();
    private:
        friend class SshClient;
        SshClient *m_client = nullptr;
        _LIBSSH2_SFTP_HANDLE *m_handle = nullptr;
        qint64 m_size = 0;
        qint64 m_position = -1;
    };
    bool openFile(const QString &path, File *file, QString *error);

    // Runs a command on the server. stdinData is sent and closed; stdout chunks are passed to onOutput.
    // cancel and stop (both optional) abort the run when either becomes true. Returns false on transport failure.
    bool exec(const QByteArray &command, const QByteArray &stdinData,
              const std::function<void(const QByteArray &)> &onOutput, int *exitStatus, QString *error,
              const std::atomic_bool *cancel = nullptr, const std::atomic_bool *stop = nullptr);

private:
    QString lastError(const char *what) const;
    int m_socket = -1;
    _LIBSSH2_SESSION *m_session = nullptr;
    _LIBSSH2_SFTP *m_sftp = nullptr;
    QString m_fingerprint;
    std::atomic_bool m_aborted{false};
    std::mutex m_socketMutex; // guards publishing, shutting down and closing the socket across threads
};

// Read-only random access device over a remote file with a small block cache; lets the tag parsers read
// header and footer ranges without transferring the whole file.
class RemoteFileDevice : public QIODevice
{
public:
    RemoteFileDevice(SshClient::File *file, QObject *parent = nullptr);
    bool isSequential() const override { return false; }
    qint64 size() const override { return m_file->size(); }
    bool seek(qint64 pos) override;
    qint64 bytesTransferred() const { return m_transferred; }

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    static constexpr qint64 blockSize = 64 * 1024;
    SshClient::File *m_file;
    qint64 m_blockStart = -1;
    QByteArray m_block;
    qint64 m_transferred = 0;
};
