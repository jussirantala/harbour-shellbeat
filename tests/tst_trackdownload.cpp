#include "trackdownload.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

namespace {
bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const QString name = QString::fromUtf8("Sävel – original.FLAC");
    const QString original = QDir(directory.path()).filePath(name);
    CHECK(QDir(directory.path()).mkdir("out"));
    const QDir output(QDir(directory.path()).filePath("out"));
    const QString destination = output.filePath(name);
    QByteArray bytes(300003, Qt::Uninitialized);
    for (int i = 0; i < bytes.size(); ++i) bytes[i] = char((i * 13 + i / 37) & 255);
    CHECK(writeFile(original, bytes));
    TrackDownloadThread local(SftpSource(), original, destination);
    local.start();
    local.wait();
    CHECK(local.result == TrackDownload::Saved && readFile(destination) == bytes);
    CHECK(readFile(original) == bytes);
    CHECK(QFile::remove(destination));

    using namespace TrackDownload;
    std::atomic_bool cancel{false};
    const auto shortRead = [&](qint64 offset, char *data, qint64 length) {
        const qint64 chunk = qMin<qint64>(length, 7919);
        std::memcpy(data, bytes.constData() + offset, size_t(chunk));
        return chunk;
    };
    qint64 reported = -1;
    bool earlyPublication = false;
    const auto progress = [&](qint64 copied, qint64) {
        reported = copied;
        earlyPublication = earlyPublication || QFileInfo::exists(destination);
    };
    CHECK(save(destination, bytes.size(), shortRead, progress, cancel) == Saved);
    CHECK(reported == bytes.size() && !earlyPublication && readFile(destination) == bytes);
    CHECK(save(destination, bytes.size(), shortRead, progress, cancel) == Collision);
    CHECK(readFile(destination) == bytes);
    CHECK(QFile::remove(destination));

    for (const qint64 failure : {qint64(0), qint64(-1)}) { // premature EOF or failed remote read
        const auto interrupted = [&](qint64 offset, char *data, qint64 length) {
            return offset == 0 ? shortRead(offset, data, length) : failure;
        };
        CHECK(save(destination, bytes.size(), interrupted, progress, cancel) == ReadFailed);
        CHECK(output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }
    CHECK(save(destination, bytes.size(), shortRead, [&](qint64 copied, qint64) {
        if (copied > 0) cancel = true;
    }, cancel) == Cancelled);
    CHECK(output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    cancel = false;
    CHECK(save(output.filePath("missing/track.flac"), bytes.size(), shortRead, progress, cancel) == WriteFailed);

    // Another writer may claim the filename after the initial existence check.
    bool created = false;
    CHECK(save(destination, bytes.size(), shortRead, [&](qint64 copied, qint64 total) {
        if (copied == total) created = writeFile(destination, "other writer");
    }, cancel) == Collision);
    CHECK(created && readFile(destination) == "other writer");
    CHECK(output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot) == QStringList{name});
    CHECK(QFile::remove(destination));
    CHECK(QFile::link(output.filePath("absent.flac"), destination));
    CHECK(save(destination, bytes.size(), shortRead, progress, cancel) == Collision);
    CHECK(QFileInfo(destination).isSymLink());
    // Streams of unknown length (Download as MP3): published only after a complete run, never over an existing file.
    CHECK(QFile::remove(destination));
    const QString converted = output.filePath(QString::fromUtf8("Sävel – original.mp3"));
    const auto streaming = [&](qint64 failAfter, Result failure) {
        return [&, failAfter, failure](const Write &write) -> Result {
            for (qint64 offset = 0; offset < bytes.size(); offset += 4096) {
                if (offset >= failAfter) return failure;
                if (!write(bytes.constData() + offset, qMin<qint64>(4096, bytes.size() - offset))) return WriteFailed;
            }
            return Saved;
        };
    };
    CHECK(saveStream(converted, streaming(bytes.size() + 1, ConvertFailed), cancel) == Saved && readFile(converted) == bytes);
    CHECK(saveStream(converted, streaming(bytes.size() + 1, ConvertFailed), cancel) == Collision && readFile(converted) == bytes);
    CHECK(QFile::remove(converted));
    for (const Result failure : {ConvertFailed, Cancelled, ReadFailed}) { // partial output is discarded
        CHECK(saveStream(converted, streaming(100000, failure), cancel) == failure);
        CHECK(output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }
    CHECK(saveStream(output.filePath("missing/track.mp3"), streaming(bytes.size() + 1, ConvertFailed), cancel) == WriteFailed);
    bool produced = false;
    cancel = true;
    CHECK(saveStream(converted, [&](const Write &) -> Result { produced = true; return Saved; }, cancel) == Cancelled && !produced);
    cancel = false;
    CHECK(saveStream(converted, [&](const Write &write) -> Result {
        return write(bytes.constData(), 10) && writeFile(converted, "other writer") ? Saved : WriteFailed; // claimed mid-transfer
    }, cancel) == Collision && readFile(converted) == "other writer");
    CHECK(output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot) == QStringList{QString::fromUtf8("Sävel – original.mp3")});
    std::puts("Track download: exact bytes, short reads, streamed (MP3) output, cancellation, clean failures, no-clobber publication");
    return 0;
}
