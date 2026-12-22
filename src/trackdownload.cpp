#include "trackdownload.h"
#include "sourceconnect.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryFile>
#include <cerrno>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace TrackDownload {
Result save(const QString &destination, qint64 size, const Read &read, const Progress &progress,
            const std::atomic_bool &cancel)
{
    if (cancel) return Cancelled;
    if (size < 0) return ReadFailed;
    const QFileInfo target(destination);
    if (target.exists() || target.isSymLink()) return Collision;
    QTemporaryFile temp(target.dir().filePath(QStringLiteral(".shellbeat-download-XXXXXX")));
    if (!temp.open()) return WriteFailed;
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    progress(0, size);
    qint64 offset = 0;
    while (offset < size) {
        if (cancel) return Cancelled;
        const qint64 wanted = qMin<qint64>(buffer.size(), size - offset);
        const qint64 bytes = read(offset, buffer.data(), wanted);
        if (cancel) return Cancelled;
        if (bytes <= 0 || bytes > wanted) return ReadFailed;
        if (temp.write(buffer.constData(), bytes) != bytes) return WriteFailed;
        offset += bytes;
        progress(offset, size);
    }
    if (!temp.flush() || ::fsync(temp.handle()) != 0) return WriteFailed;
    const QByteArray from = QFile::encodeName(temp.fileName());
    const QByteArray to = QFile::encodeName(destination);
    if (cancel) return Cancelled;
    // Publish only a complete file, without replacing anything (including a symlink created mid-transfer).
    // QFile::rename can fall back to a visible copy; QSaveFile replaces the target.
#ifdef SYS_renameat2
    constexpr unsigned renameNoReplace = 1;
    if (::syscall(SYS_renameat2, AT_FDCWD, from.constData(), AT_FDCWD, to.constData(), renameNoReplace) == 0) return Saved;
    if (errno == EEXIST) return Collision;
    if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) return WriteFailed;
#endif
    // Older kernels/filesystems can publish with a hard link instead. QTemporaryFile removes the temporary name.
    if (::link(from.constData(), to.constData()) == 0) return Saved;
    return errno == EEXIST ? Collision : WriteFailed;
}
}

void TrackDownloadThread::cancel()
{
    m_cancel = true;
    std::lock_guard<std::mutex> lock(m_connectionMutex);
    if (m_connected) m_client.abort();
}

void TrackDownloadThread::run()
{
    if (m_cancel) { result = TrackDownload::Cancelled; return; }
    const QFileInfo target(m_destination);
    if (target.exists() || target.isSymLink()) { result = TrackDownload::Collision; return; }
    QElapsedTimer timer;
    const auto report = [&](qint64 bytes, qint64 size) {
        if (timer.isValid() && timer.elapsed() < 150 && bytes != size) return;
        timer.start();
        emit progress(size == 0 ? 1.0 : double(bytes) / double(size));
    };
    if (source.id.isEmpty()) {
        QFile file(path);
        if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) return;
        result = TrackDownload::save(m_destination, file.size(), [&](qint64, char *data, qint64 length) {
            return file.read(data, length);
        }, report, m_cancel);
    } else {
        SshClient::File file;
        QString error;
        const bool connected = SourceConnect::openSource(m_client, source, &error, nullptr, &m_cancel) == SshClient::Ok;
        {
            // openSource can move the winner's connection into m_client; only abort it after that handoff.
            std::lock_guard<std::mutex> lock(m_connectionMutex);
            m_connected = connected;
        }
        if (connected && !m_cancel && m_client.openSftp(&error) && m_client.openFile(path, &file, &error)) {
            result = TrackDownload::save(m_destination, file.size(), [&](qint64 offset, char *data, qint64 length) {
                return file.readAt(offset, data, length);
            }, report, m_cancel);
        } else if (m_cancel) {
            result = TrackDownload::Cancelled;
        }
        file.close();
        m_client.close();
    }
}
