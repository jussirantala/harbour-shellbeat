#include "trackdownload.h"
#include "sourceconnect.h"
#include "transcode.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryFile>
#include <cerrno>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace TrackDownload {
bool fixUnsizedId3Tag(QIODevice &file)
{
    if (!file.seek(0)) return false;
    const QByteArray header = file.read(10);
    if (header.size() < 10 || !header.startsWith("ID3") || header.mid(6, 4) != QByteArray(4, '\0')) return false;
    const int version = uchar(header.at(3));
    if (version != 3 && version != 4) return false;
    const auto unchanged = [] {
        qWarning("MP3 download: could not find the end of the ID3 tag, left it as written");
        return false;
    };
    if (header.at(5) != 0) return unchanged(); // unsynchronisation or an extended header: not what ffmpeg writes
    const qint64 total = file.size();
    const auto isSync = [](const QByteArray &bytes, int at) {
        return bytes.size() > at + 1 && uchar(bytes.at(at)) == 0xFF && (uchar(bytes.at(at + 1)) & 0xE0) == 0xE0;
    };
    qint64 position = 10;
    for (;;) {
        if (!file.seek(position)) return unchanged();
        const QByteArray frame = file.read(10);
        if (frame.size() < 2) return unchanged();
        if (isSync(frame, 0)) break; // the audio follows the last frame directly
        if (frame.at(0) == 0) {
            // Padding: zero bytes up to the first audio frame.
            for (;;) {
                if (position >= total) return unchanged();
                if (!file.seek(position)) return unchanged();
                const QByteArray chunk = file.read(4096);
                if (chunk.isEmpty()) return unchanged();
                int skipped = 0;
                while (skipped < chunk.size() && chunk.at(skipped) == 0) ++skipped;
                position += skipped;
                if (skipped < chunk.size()) break;
            }
            if (!file.seek(position)) return unchanged();
            if (!isSync(file.read(2), 0)) return unchanged();
            break;
        }
        if (frame.size() < 10) return unchanged();
        for (int i = 0; i < 4; ++i) {
            const char c = frame.at(i);
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return unchanged();
        }
        qint64 size = 0;
        for (int i = 4; i < 8; ++i) {
            const uchar b = uchar(frame.at(i));
            if (version == 4 && b > 0x7F) return unchanged();
            size = (size << (version == 4 ? 7 : 8)) | b;
        }
        position += 10 + size;
        if (position >= total) return unchanged();
    }
    const qint64 tagSize = position - 10;
    if (tagSize >= (qint64(1) << 28)) return unchanged();
    QByteArray synchsafe(4, '\0');
    for (int i = 0; i < 4; ++i) synchsafe[i] = char((tagSize >> (21 - 7 * i)) & 0x7F);
    return file.seek(6) && file.write(synchsafe) == 4;
}

Result saveStream(const QString &destination, const Produce &produce, const std::atomic_bool &cancel,
                  const Finish &finish)
{
    if (cancel) return Cancelled;
    const QFileInfo target(destination);
    if (target.exists() || target.isSymLink()) return Collision;
    QTemporaryFile temp(target.dir().filePath(QStringLiteral(".shellbeat-download-XXXXXX")));
    if (!temp.open()) return WriteFailed;
    const Result produced = produce([&](const char *data, qint64 length) { return temp.write(data, length) == length; });
    if (produced != Saved) return produced;
    if (finish) finish(temp);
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

Result save(const QString &destination, qint64 size, const Read &read, const Progress &progress,
            const std::atomic_bool &cancel)
{
    if (cancel) return Cancelled;
    if (size < 0) return ReadFailed;
    return saveStream(destination, [&](const Write &write) -> Result {
        QByteArray buffer(128 * 1024, Qt::Uninitialized);
        progress(0, size);
        qint64 offset = 0;
        while (offset < size) {
            if (cancel) return Cancelled;
            const qint64 wanted = qMin<qint64>(buffer.size(), size - offset);
            const qint64 bytes = read(offset, buffer.data(), wanted);
            if (cancel) return Cancelled;
            if (bytes <= 0 || bytes > wanted) return ReadFailed;
            if (!write(buffer.constData(), bytes)) return WriteFailed;
            offset += bytes;
            progress(offset, size);
        }
        return Saved;
    }, cancel);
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
    } else if (m_mp3Kbps > 0) {
        runMp3(report);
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

void TrackDownloadThread::runMp3(const std::function<void(qint64 bytes, qint64 total)> &report)
{
    QString error;
    const bool connected = SourceConnect::openSource(m_client, source, &error, nullptr, &m_cancel) == SshClient::Ok;
    {
        std::lock_guard<std::mutex> lock(m_connectionMutex);
        m_connected = connected;
    }
    if (!connected || m_cancel) {
        if (m_cancel) result = TrackDownload::Cancelled;
        m_client.close();
        return;
    }
    const qint64 estimate = qint64(m_durationSeconds) * m_mp3Kbps * 125; // CBR: bytes per second = kbps * 1000 / 8
    // A cover that cannot be copied into an MP3 makes ffmpeg fail before any output; that run is repeated without it.
    bool retryWithoutCover = false;
    const auto convert = [&](bool withCover) -> TrackDownload::Result {
        const QByteArray command = ffmpegMp3Command(path, m_mp3Kbps, withCover);
        return TrackDownload::saveStream(m_destination, [&](const TrackDownload::Write &write) -> TrackDownload::Result {
            if (command.isEmpty()) return TrackDownload::ConvertFailed;
            qint64 written = 0;
            bool failedWrite = false;
            std::atomic_bool stop{false}; // ends the remote command as soon as its output is no longer wanted
            int status = -1;
            const auto onOutput = [&](const QByteArray &data) {
                if (failedWrite || m_cancel) { stop = true; return; }
                if (!write(data.constData(), data.size())) { failedWrite = true; stop = true; return; }
                written += data.size();
                if (estimate > 0) report(written, qMax(estimate, written + 1)); // never reaches 100 % before the end
            };
            const bool ran = m_client.exec(command, QByteArray(), onOutput, &status, &error, &m_cancel, &stop);
            if (m_cancel) return TrackDownload::Cancelled;
            if (failedWrite) return TrackDownload::WriteFailed;
            retryWithoutCover = withCover && ran && status != 0 && written == 0;
            return ran && status == 0 && written > 0 ? TrackDownload::Saved : TrackDownload::ConvertFailed;
        }, m_cancel, [](QIODevice &file) { TrackDownload::fixUnsizedId3Tag(file); });
    };
    result = convert(true);
    if (result == TrackDownload::ConvertFailed && retryWithoutCover) result = convert(false);
    if (m_cancel && result != TrackDownload::Saved) result = TrackDownload::Cancelled;
    m_client.close();
}
