#include "localmusic.h"

#include <QDirIterator>
#include <QFile>
#include <QIODevice>
#include <QFileInfo>
#include <QSet>
#include <QtEndian>
#include <algorithm>
#include <climits>

namespace {
constexpr int maxTagBytes = 4 * 1024 * 1024;

quint32 be32(const char *p) { return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(p)); }
quint32 le32(const char *p) { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(p)); }

int syncSafe(const char *p)
{
    int size = 0;
    for (int i = 0; i < 4; ++i) {
        const uchar byte = p[i];
        if (byte & 128) return -1;
        size = (size << 7) | byte;
    }
    return size;
}

QString clean(QString text)
{
    const int end = text.indexOf(QChar(0));
    if (end >= 0) text.truncate(end);
    return text.trimmed();
}

int parseTrackNumber(const QString &text)
{
    // "3" or "3/12"
    bool ok = false;
    const int number = text.section(QLatin1Char('/'), 0, 0).trimmed().toInt(&ok);
    return ok && number > 0 && number < 10000 ? number : 0;
}

QString id3Text(const QByteArray &frame)
{
    if (frame.size() < 2) return {};
    const char *p = frame.constData() + 1;
    int length = frame.size() - 1;
    switch (frame[0]) {
    case 0: return clean(QString::fromLatin1(p, length));
    case 3: return clean(QString::fromUtf8(p, length));
    case 1:
    case 2: {
        bool little = false;
        if (frame[0] == 1) {
            if (length < 2) return {};
            const quint16 bom = (uchar(p[0]) << 8) | uchar(p[1]);
            if (bom != 0xfeff && bom != 0xfffe) return {};
            little = bom == 0xfffe;
            p += 2;
            length -= 2;
        }
        QString text;
        for (int i = 0; i + 1 < length; i += 2) {
            const ushort c = little ? ((uchar(p[i + 1]) << 8) | uchar(p[i]))
                                    : ((uchar(p[i]) << 8) | uchar(p[i + 1]));
            if (!c) break;
            text.append(QChar(c));
        }
        return text.trimmed();
    }
    default: return {};
    }
}

void readMp3(QIODevice &file, LocalTrack &track)
{
    const QByteArray header = file.read(10);
    if (header.size() == 10 && header.startsWith("ID3")) {
        const int version = header[3];
        const int size = syncSafe(header.constData() + 6);
        // Transformations (e.g. unsynchronisation) are not supported in this reader.
        if ((version == 3 || version == 4) && size > 0 && size <= maxTagBytes && !(header[5] & 0x80)) {
            const QByteArray tag = file.read(size);
            int pos = 0;
            if ((header[5] & 0x40) && tag.size() >= 4) {
                const qint64 extended = version == 4 ? syncSafe(tag.constData()) : qint64(be32(tag.constData())) + 4;
                pos = extended >= 4 && extended <= tag.size() ? int(extended) : tag.size();
            }
            while (tag.size() - pos >= 10 && tag[pos] != 0) {
                const char *p = tag.constData() + pos;
                const qint64 length = version == 4 ? syncSafe(p + 4) : qint64(be32(p + 4));
                pos += 10;
                if (length <= 0 || length > tag.size() - pos) break;
                if (!p[9]) {
                    const QByteArray id(p, 4);
                    if (id == "TIT2" && track.title.isEmpty()) track.title = id3Text(tag.mid(pos, length));
                    if (id == "TPE1" && track.artist.isEmpty()) track.artist = id3Text(tag.mid(pos, length));
                    if (id == "TALB" && track.album.isEmpty()) track.album = id3Text(tag.mid(pos, length));
                    if (id == "TRCK" && !track.number) track.number = parseTrackNumber(id3Text(tag.mid(pos, length)));
                }
                pos += length;
            }
        }
    }
    if (file.size() < 128 || !file.seek(file.size() - 128)) return;
    const QByteArray footer = file.read(128);
    if (footer.size() != 128 || !footer.startsWith("TAG")) return;
    if (track.title.isEmpty()) track.title = clean(QString::fromLatin1(footer.constData() + 3, 30));
    if (track.artist.isEmpty()) track.artist = clean(QString::fromLatin1(footer.constData() + 33, 30));
    if (track.album.isEmpty()) track.album = clean(QString::fromLatin1(footer.constData() + 63, 30));
    // ID3v1.1: a zero byte before the track byte marks it as present.
    if (!track.number && footer[125] == 0 && footer[126] > 0) track.number = uchar(footer[126]);
}

void readVorbisComments(const QByteArray &block, LocalTrack &track)
{
    int pos = 0;
    auto takeLength = [&]() -> qint64 {
        if (block.size() - pos < 4) return -1;
        const quint32 n = le32(block.constData() + pos);
        pos += 4;
        return n;
    };
    const qint64 vendor = takeLength();
    if (vendor < 0 || vendor > block.size() - pos) return;
    pos += vendor;
    const qint64 count = takeLength();
    if (count < 0 || count > (block.size() - pos) / 4) return;
    for (int i = 0; i < count; ++i) {
        const qint64 length = takeLength();
        if (length < 0 || length > block.size() - pos) return;
        const QByteArray entry = block.mid(pos, length);
        pos += length;
        const int separator = entry.indexOf('=');
        if (separator < 0) continue;
        const QByteArray key = entry.left(separator).toUpper();
        const QString value = clean(QString::fromUtf8(entry.constData() + separator + 1, entry.size() - separator - 1));
        if (key == "TITLE" && track.title.isEmpty()) track.title = value;
        if (key == "ARTIST" && track.artist.isEmpty()) track.artist = value;
        if (key == "ALBUM" && track.album.isEmpty()) track.album = value;
        if (key == "TRACKNUMBER" && !track.number) track.number = parseTrackNumber(value);
    }
}

void readFlac(QIODevice &file, LocalTrack &track)
{
    if (file.read(4) != "fLaC") return;
    while (true) {
        const QByteArray header = file.read(4);
        if (header.size() != 4) return;
        const quint32 packed = be32(header.constData());
        const int type = (packed >> 24) & 127;
        const int length = packed & 0xffffff;
        if (length > file.size() - file.pos()) return;
        if (type == 4 && length <= maxTagBytes) {
            readVorbisComments(file.read(length), track);
            return;
        }
        if ((packed & 0x80000000) || !file.seek(file.pos() + length)) return;
    }
}

// Ogg Vorbis / Opus: the comment header is the second packet of the first logical stream.
void readOgg(QIODevice &file, LocalTrack &track)
{
    QByteArray packet;
    int completed = 0;
    for (int pages = 0; pages < 64; ++pages) {
        const QByteArray header = file.read(27);
        if (header.size() != 27 || !header.startsWith("OggS")) return;
        const int segments = uchar(header[26]);
        const QByteArray table = file.read(segments);
        if (table.size() != segments) return;
        for (int i = 0; i < segments; ++i) {
            const int lacing = uchar(table[i]);
            const QByteArray part = file.read(lacing);
            if (part.size() != lacing) return;
            packet += part;
            if (packet.size() > maxTagBytes) return;
            if (lacing == 255) continue;
            if (++completed == 2) {
                if (packet.startsWith("OpusTags")) readVorbisComments(packet.mid(8), track);
                else if (packet.startsWith("\x03vorbis")) readVorbisComments(packet.mid(7), track);
                return;
            }
            packet.clear();
        }
    }
}

// MP4/M4A: moov > udta > meta > ilst holds iTunes-style items such as (c)nam, (c)ART, (c)alb and trkn.
struct Mp4Box {
    qint64 start = 0, headerSize = 0, size = 0;
    QByteArray type;
};

bool nextMp4Box(QIODevice &file, qint64 pos, qint64 end, Mp4Box &box)
{
    if (end - pos < 8 || !file.seek(pos)) return false;
    const QByteArray header = file.read(8);
    if (header.size() != 8) return false;
    box.start = pos;
    box.headerSize = 8;
    box.size = be32(header.constData());
    box.type = header.mid(4, 4);
    if (box.size == 1) {
        const QByteArray large = file.read(8);
        if (large.size() != 8) return false;
        box.headerSize = 16;
        box.size = qint64(qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(large.constData())));
    } else if (box.size == 0) {
        box.size = end - pos;
    }
    return box.size >= box.headerSize && box.size <= end - pos;
}

void readMp4Item(QIODevice &file, const Mp4Box &item, LocalTrack &track)
{
    const qint64 end = item.start + item.size;
    Mp4Box data;
    for (qint64 pos = item.start + item.headerSize; nextMp4Box(file, pos, end, data); pos += data.size) {
        if (data.type != "data" || data.size < data.headerSize + 8 || data.size > 65536 + data.headerSize + 8) continue;
        file.seek(data.start + data.headerSize);
        const QByteArray payload = file.read(data.size - data.headerSize).mid(8); // version/flags + locale
        const QString text = item.type == "trkn" ? QString() : clean(QString::fromUtf8(payload));
        if (item.type == "\xa9nam" && track.title.isEmpty()) track.title = text;
        else if (item.type == "\xa9" "ART" && track.artist.isEmpty()) track.artist = text;
        else if (item.type == "aART" && track.artist.isEmpty()) track.artist = text;
        else if (item.type == "\xa9" "alb" && track.album.isEmpty()) track.album = text;
        else if (item.type == "trkn" && !track.number && payload.size() >= 4)
            track.number = int(qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(payload.constData() + 2)));
        return;
    }
}

void readMp4Boxes(QIODevice &file, qint64 pos, qint64 end, int depth, LocalTrack &track)
{
    Mp4Box box;
    for (; nextMp4Box(file, pos, end, box); pos += box.size) {
        const qint64 inner = box.start + box.headerSize;
        if (depth == 0 && box.type != "moov") continue;
        if (box.type == "moov" || box.type == "udta") {
            if (depth < 3) readMp4Boxes(file, inner, box.start + box.size, depth + 1, track);
        } else if (box.type == "meta") {
            if (depth < 3) readMp4Boxes(file, inner + 4, box.start + box.size, depth + 1, track); // full box
        } else if (box.type == "ilst") {
            Mp4Box item;
            const qint64 itemsEnd = box.start + box.size;
            for (qint64 at = inner; nextMp4Box(file, at, itemsEnd, item); at += item.size) readMp4Item(file, item, track);
            return;
        }
    }
}

void readMp4(QIODevice &file, LocalTrack &track)
{
    readMp4Boxes(file, 0, file.size(), 0, track);
}
}

namespace {
bool isMusicSuffix(const QString &suffix)
{
    return suffix == "mp3" || suffix == "flac" || suffix == "m4a" || suffix == "aac" || suffix == "ogg" || suffix == "opus";
}

QStringList sortedNames(const QSet<QString> &names)
{
    QStringList list = names.toList();
    std::sort(list.begin(), list.end(), nameLess);
    return list;
}
}

LocalTrack readTrackFromDevice(QIODevice &device, const QString &path)
{
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    LocalTrack track;
    track.path = path;
    if (suffix == "flac") readFlac(device, track);
    else if (suffix == "mp3" || suffix == "aac") readMp3(device, track);
    else if (suffix == "m4a") readMp4(device, track);
    else if (suffix == "ogg" || suffix == "opus") readOgg(device, track);
    if (track.title.isEmpty()) track.title = info.completeBaseName();
    return track;
}

LocalTrack readLocalTrack(const QString &path)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) return readTrackFromDevice(file, path);
    LocalTrack track;
    track.path = path;
    track.title = QFileInfo(path).completeBaseName();
    return track;
}

bool isMusicFileName(const QString &name)
{
    return isMusicSuffix(QFileInfo(name).suffix().toLower());
}

bool nameLess(const QString &a, const QString &b)
{
    if (a.isEmpty() != b.isEmpty()) return b.isEmpty();
    const int folded = a.compare(b, Qt::CaseInsensitive);
    return folded ? folded < 0 : a < b;
}

QStringList artistNames(const LocalScan &scan)
{
    QSet<QString> names;
    for (const LocalTrack &track : scan.tracks) names.insert(track.artist);
    return sortedNames(names);
}

QStringList albumNames(const LocalScan &scan, const QString &artist)
{
    QSet<QString> names;
    for (const LocalTrack &track : scan.tracks) {
        if (track.artist == artist) names.insert(track.album);
    }
    return sortedNames(names);
}

QVector<int> trackRows(const LocalScan &scan, const QString &artist, const QString &album)
{
    QVector<int> rows;
    for (int i = 0; i < scan.tracks.size(); ++i) {
        if (scan.tracks.at(i).artist == artist && scan.tracks.at(i).album == album) rows.append(i);
    }
    std::sort(rows.begin(), rows.end(), [&scan](int a, int b) {
        const LocalTrack &x = scan.tracks.at(a);
        const LocalTrack &y = scan.tracks.at(b);
        const int numberX = x.number ? x.number : INT_MAX;
        const int numberY = y.number ? y.number : INT_MAX;
        if (numberX != numberY) return numberX < numberY;
        return x.title != y.title ? nameLess(x.title, y.title) : x.path < y.path;
    });
    return rows;
}

LocalScan scanLocalMusic(const QStringList &folders)
{
    LocalScan scan;
    QSet<QString> seen;
    for (const QString &folder : folders) {
        const QFileInfo root(folder);
        if (!root.isDir() || !root.isReadable()) {
            ++scan.unavailableFolders;
            continue;
        }
        QDirIterator entries(folder, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (entries.hasNext()) {
            entries.next();
            const QFileInfo info = entries.fileInfo();
            const QString suffix = info.suffix().toLower();
            if (!isMusicSuffix(suffix)) continue;
            const QString path = info.canonicalFilePath();
            if (path.isEmpty() || seen.contains(path)) continue;
            seen.insert(path);
            scan.tracks.append(readLocalTrack(path));
        }
    }
    return scan;
}
