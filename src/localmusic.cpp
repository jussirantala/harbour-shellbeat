#include "localmusic.h"
#include "grouping.h"
#include "mp4boxes.h"

#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QIODevice>
#include <QFileInfo>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <tuple>
#include <QtEndian>
#include <algorithm>
#include <climits>

int parseTagYear(const QString &text)
{
    const QString date = text.trimmed();
    if (date.size() < 4) return 0;
    int year = 0;
    for (int i = 0; i < 4; ++i) {
        const ushort ch = date.at(i).unicode();
        if (ch < '0' || ch > '9') return 0;
        year = year * 10 + ch - '0';
    }
    return year;
}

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

// All strings of a text frame ("TXXX": description, then the values), split at their terminators.
QStringList id3Strings(const QByteArray &frame)
{
    QStringList strings;
    if (frame.size() < 2) return strings;
    const char *p = frame.constData() + 1;
    const int length = frame.size() - 1;
    const char encoding = frame[0];
    if (encoding == 0 || encoding == 3) {
        for (const QByteArray &part : QByteArray(p, length).split('\0'))
            strings.append((encoding == 0 ? QString::fromLatin1(part) : QString::fromUtf8(part)).trimmed());
    } else if (encoding == 1 || encoding == 2) {
        QByteArray current;
        const auto finish = [&] {
            bool little = false;
            const char *q = current.constData();
            int n = current.size();
            if (encoding == 1 && n >= 2 && ((uchar(q[0]) == 0xff && uchar(q[1]) == 0xfe) || (uchar(q[0]) == 0xfe && uchar(q[1]) == 0xff))) {
                little = uchar(q[0]) == 0xff;
                q += 2;
                n -= 2;
            }
            QString text;
            for (int i = 0; i + 1 < n; i += 2)
                text.append(QChar(little ? ((uchar(q[i + 1]) << 8) | uchar(q[i])) : ((uchar(q[i]) << 8) | uchar(q[i + 1]))));
            strings.append(text.trimmed());
            current.clear();
        };
        for (int i = 0; i + 1 < length; i += 2) {
            if (!p[i] && !p[i + 1]) finish();
            else current.append(p + i, 2);
        }
        if (!current.isEmpty() || length % 2) finish();
    } else {
        return strings;
    }
    if (!strings.isEmpty() && strings.last().isEmpty()) strings.removeLast();
    return strings;
}

// What the "MusicBrainz ... Id" description of a TXXX, a freeform MP4 item or a Vorbis key means.
enum class MbidKind { None, Artist, AlbumArtist, Release };

MbidKind mbidKindOfDescription(const QString &description)
{
    const QString name = description.simplified().toLower().remove(QLatin1Char(' ')).remove(QLatin1Char('_'));
    if (name == QLatin1String("musicbrainzartistid")) return MbidKind::Artist;
    if (name == QLatin1String("musicbrainzalbumartistid")) return MbidKind::AlbumArtist;
    if (name == QLatin1String("musicbrainzalbumid")) return MbidKind::Release;
    return MbidKind::None;
}

void addMbids(LocalTrack &track, MbidKind kind, const QString &text)
{
    const QStringList ids = Grouping::musicBrainzIds(text);
    if (ids.isEmpty()) return;
    switch (kind) {
    case MbidKind::Artist: for (const QString &id : ids) if (!track.artistMbids.contains(id)) track.artistMbids.append(id); break;
    case MbidKind::AlbumArtist: for (const QString &id : ids) if (!track.albumArtistMbids.contains(id)) track.albumArtistMbids.append(id); break;
    case MbidKind::Release: if (track.releaseMbid.isEmpty()) track.releaseMbid = ids.first(); break;
    case MbidKind::None: break;
    }
}

// Several names of one tag: the credit is the names joined with ", " and the list is kept; one name is just the credit.
void assignCredit(QString &credit, QStringList &values, QStringList found)
{
    found.removeAll(QString());
    found.removeDuplicates();
    if (!credit.isEmpty() || found.isEmpty()) return;
    credit = found.join(QStringLiteral(", "));
    if (found.size() > 1) values = found;
}

void readMp3Properties(QIODevice &file, qint64 offset, LocalTrack &track)
{
    if (!file.seek(offset)) return;
    const QByteArray data = file.read(4096);
    for (int i = 0; i + 4 <= data.size(); ++i) {
        const quint32 h = be32(data.constData() + i);
        const int version = (h >> 19) & 3, layer = (h >> 17) & 3;
        const int rate = (h >> 12) & 15, sample = (h >> 10) & 3;
        if ((h >> 21) != 0x7ff || version == 1 || layer != 1 || rate == 0 || rate == 15 || sample == 3) continue;
        static const int mpeg1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
        static const int mpeg2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
        static const int rates[] = {44100, 48000, 32000};
        track.sampleRate = rates[sample] / (version == 3 ? 1 : version == 2 ? 2 : 4);
        track.bitrate = (version == 3 ? mpeg1[rate] : mpeg2[rate]) * 1000;
        const bool mono = ((h >> 6) & 3) == 3;
        const int xing = i + 4 + ((h & 0x10000) ? 0 : 2) + (version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17));
        double seconds = double(file.size() - offset - i) * 8 / track.bitrate;
        if (xing + 12 <= data.size() && (data.mid(xing, 4) == "Xing" || data.mid(xing, 4) == "Info") &&
                (be32(data.constData() + xing + 4) & 1)) {
            const quint32 frames = be32(data.constData() + xing + 8);
            if (frames > 0) {
                seconds = double(frames) * (version == 3 ? 1152 : 576) / track.sampleRate;
                track.bitrate = 0; // use file size and the frame-count duration for VBR
            }
        }
        if (seconds > 0 && seconds < 1e6) track.durationSeconds = int(seconds + 0.5);
        return;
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
                    // Only ID3v2.4 defines several values in one text frame (separated by NUL).
                    if (id == "TPE1" && track.artist.isEmpty())
                        assignCredit(track.artist, track.artistValues, version == 4 ? id3Strings(tag.mid(pos, length)) : QStringList{id3Text(tag.mid(pos, length))});
                    if (id == "TPE2" && track.albumArtist.isEmpty())
                        assignCredit(track.albumArtist, track.albumArtistValues, version == 4 ? id3Strings(tag.mid(pos, length)) : QStringList{id3Text(tag.mid(pos, length))});
                    if (id == "TALB" && track.album.isEmpty()) track.album = id3Text(tag.mid(pos, length));
                    if ((id == "TDRC" || id == "TYER") && !track.year) track.year = parseTagYear(id3Text(tag.mid(pos, length)));
                    if (id == "TRCK" && !track.number) track.number = parseTrackNumber(id3Text(tag.mid(pos, length)));
                    if (id == "TXXX") {
                        const QStringList parts = id3Strings(tag.mid(pos, length));
                        if (parts.size() >= 2) addMbids(track, mbidKindOfDescription(parts.first()), parts.mid(1).join(QLatin1Char(' ')));
                    }
                }
                pos += length;
            }
        }
    }
    if (QFileInfo(track.path).suffix().compare(QStringLiteral("mp3"), Qt::CaseInsensitive) == 0) {
        const int tagSize = header.size() == 10 && header.startsWith("ID3") ? syncSafe(header.constData() + 6) : -1;
        readMp3Properties(file, tagSize < 0 ? 0 : 10 + tagSize, track);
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
    QStringList artists, albumArtists; // repeated comments are several values
    QByteArray albumArtistKey;
    for (int i = 0; i < count; ++i) {
        const qint64 length = takeLength();
        if (length < 0 || length > block.size() - pos) break;
        const QByteArray entry = block.mid(pos, length);
        pos += length;
        const int separator = entry.indexOf('=');
        if (separator < 0) continue;
        const QByteArray key = entry.left(separator).toUpper();
        const QString value = clean(QString::fromUtf8(entry.constData() + separator + 1, entry.size() - separator - 1));
        if (key == "TITLE" && track.title.isEmpty()) track.title = value;
        if (key == "ARTIST") artists.append(value);
        if (key == "ALBUMARTIST" || key == "ALBUM ARTIST" || key == "ALBUM_ARTIST") {
            if (albumArtistKey.isEmpty()) albumArtistKey = key; // one spelling of the key only
            if (key == albumArtistKey) albumArtists.append(value);
        }
        if (key == "ALBUM" && track.album.isEmpty()) track.album = value;
        if (key == "DATE" && !track.year) track.year = parseTagYear(value);
        if (key == "TRACKNUMBER" && !track.number) track.number = parseTrackNumber(value);
        addMbids(track, mbidKindOfDescription(QString::fromLatin1(key)), value);
    }
    assignCredit(track.artist, track.artistValues, artists);
    assignCredit(track.albumArtist, track.albumArtistValues, albumArtists);
}

void readFlac(QIODevice &file, LocalTrack &track)
{
    if (file.read(4) != "fLaC") return;
    track.lossless = true;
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
        const qint64 end = file.pos() + length;
        if (type == 0 && length == 34) {
            const QByteArray block = file.read(34);
            if (block.size() == 34) {
                const quint64 packedInfo = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(block.constData() + 10));
                track.sampleRate = packedInfo >> 44;
                const quint64 samples = packedInfo & ((quint64(1) << 36) - 1);
                if (track.sampleRate) {
                    const quint64 seconds = (samples + track.sampleRate / 2) / track.sampleRate;
                    if (seconds < 1000000) track.durationSeconds = int(seconds);
                }
            }
        }
        if ((packed & 0x80000000) || !file.seek(end)) return;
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
            if (++completed == 1) {
                if (packet.startsWith("OpusHead")) track.sampleRate = 48000;
                else if (packet.size() >= 16 && packet.startsWith("\x01vorbis")) track.sampleRate = le32(packet.constData() + 12);
            }
            if (completed == 2) {
                if (packet.startsWith("OpusTags")) readVorbisComments(packet.mid(8), track);
                else if (packet.startsWith("\x03vorbis")) readVorbisComments(packet.mid(7), track);
                const qint64 tailSize = qMin<qint64>(file.size(), 65536);
                if (!track.sampleRate || !file.seek(file.size() - tailSize)) return;
                const QByteArray tail = file.read(tailSize);
                for (int at = tail.lastIndexOf("OggS"); at >= 0; at = at ? tail.lastIndexOf("OggS", at - 1) : -1) {
                    if (tail.size() - at < 27 || tail[at + 4] != 0 || !(tail[at + 5] & 4)) continue;
                    const quint64 granule = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(tail.constData() + at + 6));
                    const quint64 seconds = granule / track.sampleRate;
                    if (seconds < 1000000) { track.durationSeconds = int(seconds); break; }
                }
                return;
            }
            packet.clear();
        }
    }
}

// MP4/M4A: moov > udta > meta > ilst holds iTunes-style items such as (c)nam, (c)ART, (c)alb and trkn.
void readMp4Item(QIODevice &file, Mp4BoxReader &reader, const Mp4Box &item, LocalTrack &track)
{
    const qint64 end = item.start + item.size;
    Mp4Box data;
    if (item.type == "----") { // freeform: mean, name and one or more data boxes
        QString mean, name, values;
        for (qint64 pos = item.start + item.headerSize; reader.next(pos, end, data); pos += data.size) {
            const qint64 skip = data.type == "data" ? 8 : 4; // version/flags (and locale)
            if ((data.type != "mean" && data.type != "name" && data.type != "data") || data.size < data.headerSize + skip
                    || data.size > 4096 + data.headerSize + skip || !file.seek(data.start + data.headerSize + skip)) continue;
            const QByteArray payload = file.read(data.size - data.headerSize - skip);
            const QString text = QString::fromUtf8(payload);
            if (data.type == "mean") mean = text;
            else if (data.type == "name") name = text;
            else values += text + QLatin1Char(' ');
        }
        if (mean.compare(QLatin1String("com.apple.iTunes"), Qt::CaseInsensitive) == 0) addMbids(track, mbidKindOfDescription(name), values);
        return;
    }
    for (qint64 pos = item.start + item.headerSize; reader.next(pos, end, data); pos += data.size) {
        if (data.type != "data" || data.size < data.headerSize + 8 || data.size > 65536 + data.headerSize + 8) continue;
        if (!file.seek(data.start + data.headerSize + 8)) return; // version/flags + locale
        const qint64 length = data.size - data.headerSize - 8;
        const QByteArray payload = file.read(length);
        if (payload.size() != length) return;
        const QString text = item.type == "trkn" ? QString() : clean(QString::fromUtf8(payload));
        if (item.type == "\xa9nam" && track.title.isEmpty()) track.title = text;
        else if (item.type == "\xa9" "ART" && track.artist.isEmpty()) track.artist = text;
        else if (item.type == "aART" && track.albumArtist.isEmpty()) track.albumArtist = text;
        else if (item.type == "\xa9" "alb" && track.album.isEmpty()) track.album = text;
        else if (item.type == "\xa9" "day" && !track.year) track.year = parseTagYear(text);
        else if (item.type == "trkn" && !track.number && payload.size() >= 4)
            track.number = int(qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(payload.constData() + 2)));
        return;
    }
}

void readMp4Boxes(QIODevice &file, Mp4BoxReader &reader, qint64 pos, qint64 end, int depth, LocalTrack &track)
{
    Mp4Box box;
    for (; reader.next(pos, end, box); pos += box.size) {
        const qint64 inner = box.start + box.headerSize;
        if (depth == 0 && box.type != "moov") continue;
        if (box.type == "moov" || box.type == "udta" || box.type == "trak" || box.type == "mdia" ||
                box.type == "minf" || box.type == "stbl") {
            if (depth < 6) readMp4Boxes(file, reader, inner, box.start + box.size, depth + 1, track);
        } else if (box.type == "mvhd" && box.size - box.headerSize >= 20) {
            const QByteArray data = file.read(qMin<qint64>(32, box.size - box.headerSize));
            if (data.size() >= 20 && (data[0] == 0 || (data[0] == 1 && data.size() >= 32))) {
                const bool wide = data[0] == 1;
                const quint32 scale = be32(data.constData() + (wide ? 20 : 12));
                const quint64 duration = wide ? qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data.constData() + 24))
                                              : be32(data.constData() + 16);
                if (scale && duration / scale < 1000000) track.durationSeconds = int(double(duration) / scale + 0.5);
            }
        } else if (box.type == "stsd" && box.size - box.headerSize >= 44 && file.seek(inner + 8)) {
            const QByteArray entry = file.read(36);
            if (entry.size() == 36 && (entry.mid(4, 4) == "alac" || entry.mid(4, 4) == "mp4a")) {
                track.lossless = entry.mid(4, 4) == "alac";
                track.sampleRate = be32(entry.constData() + 32) >> 16;
            }
        } else if (box.type == "meta") {
            if (depth < 3 && box.size - box.headerSize >= 4) readMp4Boxes(file, reader, inner + 4, box.start + box.size, depth + 1, track); // full box
        } else if (box.type == "ilst") {
            Mp4Box item;
            const qint64 itemsEnd = box.start + box.size;
            for (qint64 at = inner; reader.next(at, itemsEnd, item); at += item.size) readMp4Item(file, reader, item, track);
            return;
        }
    }
}

// Use a complete chain of direct segment indexes, not a single fragment's
// duration. Limit this extra traversal to local files (no SFTP seeks).
int indexedMp4DurationMs(QIODevice &file)
{
    Mp4BoxReader reader(file);
    const qint64 end = file.size();
    quint32 trackId = 0, timescale = 0;
    quint64 ticks = 0;
    bool initialized = false;
    qint64 pos = 0;
    while (pos < end) {
        Mp4Box box;
        if (!reader.next(pos, end, box)) return 0;
        pos += box.size;
        if (!initialized && box.type == "moov" && box.size > box.headerSize) {
            initialized = true;
            continue;
        }
        if (box.type == "styp") {
            if (!reader.next(pos, end, box)) return 0;
            pos += box.size;
            if (box.type != "sidx") return 0;
        }
        if (box.type != "sidx") {
            if (timescale || box.type == "moof" || box.type == "mdat") return 0;
            continue;
        }
        if (!initialized) return 0;
        const qint64 length = box.size - box.headerSize;
        if (length != 36 && length != 44) return 0;
        const QByteArray index = file.read(length);
        if (index.size() != length) return 0;
        const char *data = index.constData();
        const bool wide = be32(data) == 0x01000000 && length == 44;
        if (!wide && (be32(data) != 0 || length != 36)) return 0;
        const quint32 id = be32(data + 4), scale = be32(data + 8);
        const quint64 start = wide ? qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data + 12)) : be32(data + 12);
        const quint64 offset = wide ? qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data + 20)) : be32(data + 16);
        const char *reference = data + (wide ? 28 : 20);
        if (!id || !scale || (timescale && (id != trackId || scale != timescale)) || start != ticks || offset || be32(reference) != 1)
            return 0;
        const quint32 size = be32(reference + 4), duration = be32(reference + 8);
        if (!duration || (size & 0x80000000u) || size > quint64(end - pos)) return 0;
        const qint64 segmentEnd = pos + size;
        Mp4Box fragment, media;
        if (!reader.next(pos, segmentEnd, fragment) || fragment.type != "moof" || fragment.size == fragment.headerSize ||
            !reader.next(pos + fragment.size, segmentEnd, media) || media.type != "mdat" || media.size == media.headerSize ||
            media.start + media.size != segmentEnd) return 0;
        pos = segmentEnd;
        trackId = id;
        timescale = scale;
        ticks += duration;
    }
    if (!timescale || ticks / timescale >= 1000000) return 0;
    return qMax(1, int((ticks * 1000 + timescale / 2) / timescale));
}

void readMp4(QIODevice &file, LocalTrack &track)
{
    Mp4BoxReader reader(file);
    readMp4Boxes(file, reader, 0, file.size(), 0, track);
}
void readWav(QIODevice &file, LocalTrack &track)
{
    const QByteArray header = file.read(12);
    if (header.size() != 12 || !header.startsWith("RIFF") || header.mid(8) != "WAVE") return;
    int bytesPerSecond = 0;
    for (int chunk = 0; chunk < 64; ++chunk) {
        const QByteArray info = file.read(8);
        if (info.size() != 8) break;
        const quint32 length = le32(info.constData() + 4);
        const qint64 end = file.pos() + length + (length & 1);
        if (length > file.size() - file.pos()) break;
        if (info.startsWith("fmt ") && length >= 16) {
            const QByteArray fmt = file.read(16);
            if (fmt.size() != 16) break;
            track.lossless = (uchar(fmt[0]) == 1 || uchar(fmt[0]) == 3 || uchar(fmt[0]) == 0xfe);
            track.sampleRate = le32(fmt.constData() + 4);
            bytesPerSecond = le32(fmt.constData() + 8);
        } else if (info.startsWith("data") && bytesPerSecond > 0) {
            track.durationSeconds = int(double(length) / bytesPerSecond + 0.5);
            break;
        }
        if (!file.seek(end)) break;
    }
}

}

namespace {
bool isMusicSuffix(const QString &suffix)
{
    return suffix == "mp3" || suffix == "flac" || suffix == "m4a" || suffix == "aac" || suffix == "ogg" || suffix == "opus" || suffix == "wav" || suffix == "alac";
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
    else if (isMp4AudioFile(suffix)) readMp4(device, track);
    else if (suffix == "wav") readWav(device, track);
    else if (suffix == "ogg" || suffix == "opus") readOgg(device, track);
    track.hasAudioProperties = true;
    if (track.artist.isEmpty()) {
        track.artist = track.albumArtist;
        track.artistValues = track.albumArtistValues;
    }
    if (track.bitrate <= 0 && track.durationSeconds > 0 && device.size() > 0)
        track.bitrate = int(qMin<double>(INT_MAX, double(device.size()) * 8 / track.durationSeconds));
    if (track.title.isEmpty()) track.title = info.completeBaseName();
    return track;
}

LocalTrack readLocalTrack(const QString &path)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        LocalTrack track = readTrackFromDevice(file, path);
        if (isMp4AudioFile(QFileInfo(path).suffix().toLower())) {
            track.indexedDurationMs = indexedMp4DurationMs(file);
            if (track.indexedDurationMs > 0) {
                track.durationSeconds = (track.indexedDurationMs + 500) / 1000;
                track.bitrate = int(qMin<double>(INT_MAX, double(file.size()) * 8000 / track.indexedDurationMs));
            }
        }
        return track;
    }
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

QString albumCredit(const LocalTrack &track)
{
    return track.albumArtist.isEmpty() ? track.artist : track.albumArtist;
}

namespace {
QString normalizedAlbumTag(const QString &tag) { return Grouping::key(tag); }

int discFolderNumber(const QString &folder)
{
    static const QRegularExpression disc(QStringLiteral(R"(^(?:cd|disc|disk)[ _-]*([0-9]+)$)"),
                                         QRegularExpression::CaseInsensitiveOption);
    return disc.match(QFileInfo(folder).fileName()).captured(1).toInt();
}

QString albumFolder(const LocalTrack &track)
{
    const QString folder = QFileInfo(track.path).path();
    const QString parent = QFileInfo(folder).path();
    // Do not infer a shared release for unknown tags or source-root disc folders.
    if (!normalizedAlbumTag(track.album).isEmpty() && !normalizedAlbumTag(albumCredit(track)).isEmpty()
            && parent != QStringLiteral("/") && parent != QStringLiteral(".") && discFolderNumber(folder) > 0)
        return parent;
    return folder;
}

QString mbidAlbumKey(const LocalTrack &track)
{
    return QString::fromUtf8(QJsonDocument(QJsonArray{QStringLiteral("mb"), track.releaseMbid, track.sourceId}).toJson(QJsonDocument::Compact));
}

QString folderAlbumKey(const LocalTrack &track, const QString &creditId, const QString &folder)
{
    const QJsonArray fields{normalizedAlbumTag(track.album), creditId, track.sourceId, folder};
    return QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
}

// The one year all known years of the rows agree on; 0 when no row has a year or the years differ.
int agreedYear(const LocalScan &scan, const QVector<int> &rows)
{
    int year = 0;
    for (int row : rows) {
        const int rowYear = scan.tracks.at(row).year;
        if (rowYear <= 0) continue;
        if (year && year != rowYear) return 0;
        year = rowYear;
    }
    return year;
}

bool yearsCompatible(int a, int b) { return !a || !b || a == b; }

// One key per row. Rows with the same album title, album credit and source form one album whatever their folder,
// except that releases with conflicting known years or conflicting release MBIDs stay apart. A release MBID names
// the release on its own. Rows without an album title or credit are never merged across folders.
QVector<QString> albumKeys(const LocalScan &scan, const ArtistGroups &groups)
{
    QVector<QString> keys(scan.tracks.size());
    struct Folder { QString name; QVector<int> rows; int year = 0; };
    struct Base { QHash<QString, QVector<int>> mbidRows; QHash<QString, Folder> folders; };
    QHash<QString, Base> bases;
    for (int i = 0; i < scan.tracks.size(); ++i) {
        const LocalTrack &track = scan.tracks.at(i);
        const QString creditId = groups.credit(i);
        if (!track.releaseMbid.isEmpty()) keys[i] = mbidAlbumKey(track);
        const bool mergeable = !normalizedAlbumTag(track.album).isEmpty() && !normalizedAlbumTag(albumCredit(track)).isEmpty();
        if (!mergeable) {
            if (keys.at(i).isEmpty()) keys[i] = folderAlbumKey(track, creditId, albumFolder(track));
            continue;
        }
        const QString baseId = QString::fromUtf8(QJsonDocument(QJsonArray{normalizedAlbumTag(track.album), creditId, track.sourceId})
                                                     .toJson(QJsonDocument::Compact));
        Base &base = bases[baseId];
        if (!track.releaseMbid.isEmpty()) {
            base.mbidRows[track.releaseMbid].append(i);
        } else {
            Folder &folder = base.folders[albumFolder(track)];
            folder.name = albumFolder(track);
            folder.rows.append(i);
        }
    }
    for (Base &base : bases) {
        struct Release { QString key; int year; };
        QVector<Release> releases;
        QStringList mbids = base.mbidRows.keys();
        std::sort(mbids.begin(), mbids.end());
        for (const QString &mbid : mbids) {
            const QVector<int> &rows = base.mbidRows.value(mbid);
            releases.append({keys.at(rows.first()), agreedYear(scan, rows)});
        }
        QVector<Folder> folders = base.folders.values().toVector();
        for (Folder &folder : folders) folder.year = agreedYear(scan, folder.rows);
        // Folders with a known year first, so that a folder without one joins the first release it can.
        std::sort(folders.begin(), folders.end(), [](const Folder &a, const Folder &b) {
            if ((a.year == 0) != (b.year == 0)) return b.year == 0;
            return a.name < b.name;
        });
        for (const Folder &folder : folders) {
            int target = -1;
            for (int r = 0; r < releases.size() && target < 0; ++r) {
                if (yearsCompatible(releases.at(r).year, folder.year)) target = r;
            }
            if (target < 0) {
                const LocalTrack &first = scan.tracks.at(folder.rows.first());
                releases.append({folderAlbumKey(first, groups.credit(folder.rows.first()), folder.name), folder.year});
                target = releases.size() - 1;
            } else if (!releases.at(target).year) {
                releases[target].year = folder.year;
            }
            for (int row : folder.rows) keys[row] = releases.at(target).key;
        }
    }
    return keys;
}
}

void AlbumIndex::rebuild(const LocalScan &scan)
{
    m_keysByRow.clear();
    m_rowsByKey.clear();
    m_keysByArtist.clear();
    m_albumLabels.clear();
    m_searchText.clear();
    m_groups.build(scan);
    m_searchText.reserve(scan.tracks.size());
    const QVector<QString> keys = albumKeys(scan, m_groups);
    for (int i = 0; i < scan.tracks.size(); ++i) {
        const LocalTrack &track = scan.tracks.at(i);
        const QString &key = keys.at(i);
        m_keysByRow.append(key);
        m_rowsByKey[key].append(i);
        m_searchText.append(Grouping::searchText(track.title) + QLatin1Char('\n') + Grouping::searchText(track.artist) + QLatin1Char('\n')
                            + Grouping::searchText(track.album) + QLatin1Char('\n') + Grouping::searchText(track.albumArtist));
    }
    for (auto it = m_rowsByKey.begin(); it != m_rowsByKey.end(); ++it) {
        QVector<int> &rows = it.value();
        std::sort(rows.begin(), rows.end(), [&scan](int a, int b) {
            const LocalTrack &x = scan.tracks.at(a);
            const LocalTrack &y = scan.tracks.at(b);
            const int discX = discFolderNumber(QFileInfo(x.path).path());
            const int discY = discFolderNumber(QFileInfo(y.path).path());
            if (discX != discY) return discX < discY;
            const int numberX = x.number ? x.number : INT_MAX;
            const int numberY = y.number ? y.number : INT_MAX;
            if (numberX != numberY) return numberX < numberY;
            if (x.title != y.title) return nameLess(x.title, y.title);
            return std::tie(x.path, x.sourceId) < std::tie(y.path, y.sourceId);
        });
        QHash<QString, int> titles;
        for (int row : rows) ++titles[Grouping::tidy(scan.tracks.at(row).album)];
        m_albumLabels.insert(it.key(), Grouping::chooseLabel(titles));
    }
    m_sortedKeys = m_rowsByKey.keys();
    struct AlbumSortKey {
        QString title, titleKey;
        QString credit, creditKey;
    };
    QHash<QString, AlbumSortKey> sortKeys;
    sortKeys.reserve(m_sortedKeys.size());
    for (const QString &key : m_sortedKeys) {
        const QString title = m_albumLabels.value(key);
        const QString credit = m_groups.label(m_groups.credit(m_rowsByKey.value(key).first()));
        sortKeys.insert(key, {title, Grouping::key(title), credit, Grouping::key(credit)});
    }
    std::sort(m_sortedKeys.begin(), m_sortedKeys.end(), [&](const QString &a, const QString &b) {
        const AlbumSortKey &left = sortKeys.constFind(a).value();
        const AlbumSortKey &right = sortKeys.constFind(b).value();
        if (left.titleKey != right.titleKey) return nameLess(left.title, right.title);
        if (left.creditKey != right.creditKey) return nameLess(left.credit, right.credit);
        return a < b;
    });
    for (const QString &key : m_sortedKeys) {
        QSet<QString> performers;
        for (int row : m_rowsByKey.value(key)) {
            for (const QString &id : m_groups.performers(row)) performers.insert(id);
        }
        for (const QString &id : performers) m_keysByArtist[id].append(key);
    }
}

QVector<int> AlbumIndex::rowsForArtist(const QString &artist) const
{
    const QString id = m_groups.resolve(artist);
    QVector<int> result;
    for (const QString &key : m_keysByArtist.value(id)) {
        for (int row : m_rowsByKey.value(key)) {
            if (m_groups.performers(row).contains(id)) result.append(row);
        }
    }
    return result;
}

bool cachedTrackIsCurrent(const LocalTrack &cached, qint64 size, qint64 mtime)
{
    return cached.size == size && cached.mtime == mtime && cached.hasAudioProperties && !cached.needsMetadataRefresh;
}

LocalScan scanLocalMusic(const QStringList &folders, const std::atomic_bool *cancel, const QHash<QString, LocalTrack> *cached)
{
    LocalScan scan;
    QSet<QString> seen;
    for (const QString &folder : folders) {
        if (cancel && cancel->load()) return scan;
        const QFileInfo root(folder);
        if (!root.isDir() || !root.isReadable()) {
            ++scan.unavailableFolders;
            continue;
        }
        QDirIterator entries(folder, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (entries.hasNext()) {
            if (cancel && cancel->load()) return scan;
            entries.next();
            const QFileInfo info = entries.fileInfo();
            const QString suffix = info.suffix().toLower();
            if (!isMusicSuffix(suffix)) continue;
            const QString path = info.canonicalFilePath();
            if (path.isEmpty() || seen.contains(path)) continue;
            seen.insert(path);
            const qint64 size = info.size();
            const qint64 mtime = info.lastModified().toMSecsSinceEpoch() / 1000;
            const auto known = cached ? cached->constFind(path) : QHash<QString, LocalTrack>::const_iterator();
            if (cached && known != cached->constEnd() && cachedTrackIsCurrent(known.value(), size, mtime)) {
                scan.tracks.append(known.value());
                continue;
            }
            LocalTrack track = readLocalTrack(path);
            track.size = size;
            track.mtime = mtime;
            scan.tracks.append(track);
        }
    }
    return scan;
}

namespace {
QString duplicateText(QString text)
{
    static const QRegularExpression bracketed(QStringLiteral(R"(\(\s*feat\..*?\)|\[\s*feat\..*?\])"));
    static const QRegularExpression trailing(QStringLiteral(R"(\bfeat\..*$)"));
    text = text.toCaseFolded().normalized(QString::NormalizationForm_C);
    text.remove(bracketed).remove(trailing);
    QString key;
    for (QChar ch : text) {
        if (!ch.isSpace() && !ch.isPunct()) key.append(ch);
    }
    return key;
}
}

QVector<int> duplicateWinners(const QVector<LocalTrack> &tracks)
{
    QVector<int> order, winners;
    for (int i = 0; i < tracks.size(); ++i) order.append(i);
    winners = order;
    const auto rank = [&](int row) {
        const LocalTrack &t = tracks.at(row);
        return std::make_tuple(t.sourceId.isEmpty(), t.lossless, t.bitrate, t.sampleRate);
    };
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (rank(a) != rank(b)) return rank(a) > rank(b);
        return std::tie(tracks.at(a).sourceId, tracks.at(a).path) < std::tie(tracks.at(b).sourceId, tracks.at(b).path);
    });
    // Only compare against visible representatives: duration tolerance is not transitive.
    QHash<QPair<QString, QString>, QHash<int, QVector<int>>> visible;
    QVector<QString> albumTitles, albumCredits;
    for (const LocalTrack &track : tracks) {
        albumTitles.append(normalizedAlbumTag(track.album));
        albumCredits.append(normalizedAlbumTag(albumCredit(track)));
    }
    // Releases of the same title that are kept apart as albums (different credit, known years or release ids that
    // differ) may each hold the song. Copies in different folders of one album are duplicates.
    const auto separateReleases = [&](int row, int candidate) {
        if (albumTitles.at(row).isEmpty() || albumTitles.at(row) != albumTitles.at(candidate)) return false;
        const LocalTrack &track = tracks.at(row);
        const LocalTrack &other = tracks.at(candidate);
        return albumCredits.at(row) != albumCredits.at(candidate)
            || (track.year && other.year && track.year != other.year)
            || (!track.releaseMbid.isEmpty() && !other.releaseMbid.isEmpty() && track.releaseMbid != other.releaseMbid);
    };
    // Copies without a known duration are matched by file size instead.
    QHash<QPair<QString, QString>, QVector<int>> visibleBySize;
    QVector<int> priority(order.size());
    for (int i = 0; i < order.size(); ++i) {
        const int row = order.at(i);
        priority[row] = i;
        const LocalTrack &track = tracks.at(row);
        const QString title = duplicateText(track.title);
        const int duration = track.durationSeconds;
        if (title.isEmpty() || duration > INT_MAX - 3) continue;
        if (duration <= 0) {
            if (track.size <= 0) continue;
            auto &sameSong = visibleBySize[qMakePair(duplicateText(track.artist), title)];
            for (int candidate : sameSong) {
                const qint64 otherSize = tracks.at(candidate).size;
                if (qAbs(track.size - otherSize) * 20 > qMax(track.size, otherSize) || separateReleases(row, candidate)) continue;
                winners[row] = candidate;
                break;
            }
            if (winners.at(row) == row) sameSong.append(row);
            continue;
        }
        auto &byDuration = visible[qMakePair(duplicateText(track.artist), title)];
        for (int delta = -3; delta <= 3; ++delta) {
            const auto matches = byDuration.constFind(duration + delta);
            if (matches == byDuration.constEnd()) continue;
            for (int candidate : matches.value()) {
                if (priority.at(candidate) >= priority.at(winners.at(row))) break;
                if (separateReleases(row, candidate)) continue;
                winners[row] = candidate;
                break;
            }
        }
        if (winners.at(row) == row) byDuration[duration].append(row);
    }
    return winners;
}

bool isInFolder(const QString &path, const QString &folder)
{
    return path.startsWith(folder + QLatin1Char('/'));
}

QVector<LocalTrack> enabledTracks(const QVector<LocalTrack> &tracks, const QStringList &disabledFolders, const QSet<QString> &disabledSources)
{
    QVector<LocalTrack> result;
    for (const LocalTrack &t : tracks) {
        if (t.sourceId.isEmpty()) {
            bool off = false;
            for (const QString &folder : disabledFolders) off = off || isInFolder(t.path, folder);
            if (off) continue;
        } else if (disabledSources.contains(t.sourceId)) {
            continue;
        }
        result.append(t);
    }
    return result;
}
