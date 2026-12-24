#include "trackdownload.h"

#include <QBuffer>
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

// A synthetic ID3v2 tag as ffmpeg writes it to a pipe: the header size is 0 and the frames follow.
QByteArray id3Frame(const QByteArray &id, int size, int version)
{
    QByteArray frame = id;
    if (version == 4) {
        for (int shift : {21, 14, 7, 0}) frame.append(char((size >> shift) & 0x7F));
    } else {
        for (int shift : {24, 16, 8, 0}) frame.append(char((size >> shift) & 0xFF));
    }
    frame.append(QByteArray(2, '\0'));
    return frame + QByteArray(size, 'x');
}

const QByteArray mpegAudio = QByteArray("\xFF\xFB\x90\x00", 4) + QByteArray(200, '\x55');

QByteArray id3File(int version, const QByteArray &frames, int padding, const QByteArray &audio = mpegAudio)
{
    return QByteArray("ID3") + char(version) + QByteArray(6, '\0') + frames + QByteArray(padding, '\0') + audio;
}

// Runs the patch on a copy; returns the result of fixUnsizedId3Tag and the resulting bytes.
bool patched(QByteArray *bytes)
{
    QBuffer buffer(bytes);
    return buffer.open(QIODevice::ReadWrite) && TrackDownload::fixUnsizedId3Tag(buffer);
}

int syncsafeSize(const QByteArray &file)
{
    return (uchar(file[6]) << 21) | (uchar(file[7]) << 14) | (uchar(file[8]) << 7) | uchar(file[9]);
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
    // The ID3 header size ffmpeg cannot fill in on a pipe: v2.3 (plain frame sizes) and v2.4 (synchsafe), with and without padding.
    for (const int version : {3, 4}) {
        for (const int padding : {0, 1, 4090, 5000}) {
            const QByteArray frames = id3Frame("TIT2", 11, version) + id3Frame("TPE1", 140, version) + id3Frame("APIC", 20000, version);
            const int tagSize = frames.size() + padding;
            QByteArray file = id3File(version, frames, padding);
            const QByteArray expected = file.left(6) + QByteArray(1, char((tagSize >> 21) & 127)) + char((tagSize >> 14) & 127)
                                        + char((tagSize >> 7) & 127) + char(tagSize & 127) + file.mid(10);
            CHECK(patched(&file) && file == expected && syncsafeSize(file) == tagSize);
            CHECK(file.mid(10 + tagSize, 2) == QByteArray("\xFF\xFB", 2));
            CHECK(!patched(&file) && file == expected); // already sized: untouched
        }
    }
    {
        QByteArray file = id3File(3, id3Frame("TIT2", 130, 3), 3); // 130 needs the high bit of a plain size byte
        CHECK(patched(&file) && syncsafeSize(file) == 10 + 130 + 3);
    }
    // Untouched: no ID3, other versions, a size already set, a flag set, garbage frames, no audio sync, a cut tag.
    const QByteArray frames = id3Frame("TIT2", 11, 3);
    const QList<QByteArray> unchanged = {
        QByteArray("RIFF....WAVEfmt "),
        QByteArray(),
        QByteArray("ID3"),
        id3File(2, frames, 0), id3File(5, frames, 0),
        id3File(3, frames, 0, QByteArray(100, 'a')),                       // no MPEG sync after the frames
        id3File(3, frames, 3, QByteArray("\xFF\x00\x90\x00", 4)),           // 0xFF without the sync bits
        id3File(3, frames, 0, QByteArray()),
        id3File(3, QByteArray("tit2\0\0\0\x05\0\0hello", 15), 0),               // lowercase frame id
        id3File(3, QByteArray(40, '\x80'), 0),                              // binary garbage
        id3File(3, QByteArray("TIT2\0\0\x4E\x20\0\0abc", 13), 0),               // frame larger than the file
        id3File(4, QByteArray("TIT2\0\0\0\x81\0\0abc", 13), 0),                // v2.4 size with a high bit
    };
    for (const QByteArray &original : unchanged) {
        QByteArray file = original;
        CHECK(!patched(&file) && file == original);
    }
    {
        QByteArray file = id3File(3, frames, 0);
        file[9] = 5; // a size already set
        const QByteArray before = file;
        CHECK(!patched(&file) && file == before);
        file = id3File(3, frames, 0);
        file[5] = char(0x40); // extended header flag
        const QByteArray flagged = file;
        CHECK(!patched(&file) && file == flagged);
    }
    // The finish hook runs on the complete file before it is published.
    {
        const QByteArray file = id3File(3, id3Frame("TIT2", 50, 3), 10);
        const QString mp3 = output.filePath("tagged.mp3");
        CHECK(saveStream(mp3, [&](const Write &write) -> Result {
            return write(file.constData(), file.size()) ? Saved : WriteFailed;
        }, cancel, [](QIODevice &temp) { TrackDownload::fixUnsizedId3Tag(temp); }) == Saved);
        const QByteArray saved = readFile(mp3);
        CHECK(saved.size() == file.size() && syncsafeSize(saved) == 10 + 50 + 10 && saved.mid(10) == file.mid(10));
        CHECK(QFile::remove(mp3));
    }
    std::puts("Track download: exact bytes, short reads, streamed (MP3) output, cancellation, clean failures, no-clobber publication");
    return 0;
}
