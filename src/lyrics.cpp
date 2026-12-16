#include "lyrics.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextCodec>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>
#include <algorithm>

namespace {
constexpr qint64 maxLyricsBytes = 1024 * 1024;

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

QString decodeId3Text(int encoding, const QByteArray &bytes)
{
    switch (encoding) {
    case 1: {
        if (bytes.size() >= 2 && uchar(bytes[0]) == 0xff && uchar(bytes[1]) == 0xfe)
            return QString::fromUtf16(reinterpret_cast<const ushort *>(bytes.constData() + 2), (bytes.size() - 2) / 2);
        if (bytes.size() >= 2 && uchar(bytes[0]) == 0xfe && uchar(bytes[1]) == 0xff) {
            QString s;
            for (int i = 2; i + 1 < bytes.size(); i += 2) s.append(QChar((uchar(bytes[i]) << 8) | uchar(bytes[i + 1])));
            return s;
        }
        return QString::fromUtf16(reinterpret_cast<const ushort *>(bytes.constData()), bytes.size() / 2);
    }
    case 2: {
        QString s;
        for (int i = 0; i + 1 < bytes.size(); i += 2) s.append(QChar((uchar(bytes[i]) << 8) | uchar(bytes[i + 1])));
        return s;
    }
    case 3: return QString::fromUtf8(bytes);
    default: return QString::fromLatin1(bytes);
    }
}

// USLT: encoding, language(3), content descriptor (terminated), lyrics text.
QString usltText(const QByteArray &frame)
{
    if (frame.size() < 5) return {};
    const int encoding = uchar(frame[0]);
    int pos = 4;
    if (encoding == 1 || encoding == 2) {
        while (pos + 1 < frame.size() && !(frame[pos] == 0 && frame[pos + 1] == 0)) pos += 2;
        pos += 2;
    } else {
        pos = frame.indexOf('\0', pos);
        if (pos < 0) return {};
        ++pos;
    }
    if (pos >= frame.size()) return {};
    return decodeId3Text(encoding, frame.mid(pos));
}

QString mp3Lyrics(QIODevice &file)
{
    const QByteArray header = file.read(10);
    if (header.size() != 10 || !header.startsWith("ID3")) return {};
    const int version = header[3];
    const int size = syncSafe(header.constData() + 6);
    if ((version != 3 && version != 4) || size <= 0 || (header[5] & 0x80)) return {};
    qint64 pos = 10;
    if (header[5] & 0x40) {
        const QByteArray ext = file.read(4);
        if (ext.size() != 4) return {};
        const qint64 length = version == 4 ? syncSafe(ext.constData()) : qint64(be32(ext.constData())) + 4;
        if (length < 4) return {};
        pos += length;
    }
    const qint64 end = qint64(size) + 10;
    while (end - pos >= 10 && file.seek(pos)) {
        const QByteArray frameHeader = file.read(10);
        if (frameHeader.size() != 10 || frameHeader[0] == 0) return {};
        const qint64 length = version == 4 ? syncSafe(frameHeader.constData() + 4) : qint64(be32(frameHeader.constData() + 4));
        pos += 10;
        if (length <= 0 || length > end - pos) return {};
        if (frameHeader.startsWith("USLT") && !frameHeader[9] && length <= maxLyricsBytes) {
            const QString text = usltText(file.read(length));
            if (!text.trimmed().isEmpty()) return text;
        }
        pos += length;
    }
    return {};
}

QString flacLyrics(QIODevice &file)
{
    if (file.read(4) != "fLaC") return {};
    while (true) {
        const QByteArray header = file.read(4);
        if (header.size() != 4) return {};
        const quint32 packed = be32(header.constData());
        const int type = (packed >> 24) & 127;
        const qint64 length = packed & 0xffffff;
        if (length > file.size() - file.pos()) return {};
        if (type == 4 && length <= 8 * maxLyricsBytes) {
            const QByteArray block = file.read(length);
            if (block.size() < 8) return {};
            qint64 pos = 4 + qint64(le32(block.constData()));
            if (pos + 4 > block.size()) return {};
            const quint32 count = le32(block.constData() + pos);
            pos += 4;
            for (quint32 i = 0; i < count && pos + 4 <= block.size(); ++i) {
                const qint64 n = le32(block.constData() + pos);
                pos += 4;
                if (n > block.size() - pos) return {};
                const QByteArray comment = block.mid(pos, n);
                pos += n;
                const int eq = comment.indexOf('=');
                if (eq <= 0) continue;
                const QByteArray key = comment.left(eq).toUpper();
                if (key == "LYRICS" || key == "UNSYNCEDLYRICS" || key == "UNSYNCED LYRICS") {
                    const QString text = QString::fromUtf8(comment.mid(eq + 1));
                    if (!text.trimmed().isEmpty()) return text;
                }
            }
        }
        if ((packed & 0x80000000) || !file.seek(file.pos() + length)) return {};
    }
}

struct Box {
    qint64 start = 0, headerSize = 0, size = 0;
    QByteArray type;
};

bool nextBox(QIODevice &file, qint64 pos, qint64 end, Box &box)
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

QString mp4Lyrics(QIODevice &file, qint64 pos, qint64 end, int depth)
{
    Box box;
    for (; nextBox(file, pos, end, box); pos += box.size) {
        const qint64 inner = box.start + box.headerSize;
        if (depth == 0 && box.type != "moov") continue;
        if ((box.type == "moov" || box.type == "udta") && depth < 3) {
            const QString found = mp4Lyrics(file, inner, box.start + box.size, depth + 1);
            if (!found.isEmpty()) return found;
        } else if (box.type == "meta" && depth < 3) {
            const QString found = mp4Lyrics(file, inner + 4, box.start + box.size, depth + 1);
            if (!found.isEmpty()) return found;
        } else if (box.type == "ilst") {
            Box item;
            const qint64 itemsEnd = box.start + box.size;
            for (qint64 at = inner; nextBox(file, at, itemsEnd, item); at += item.size) {
                if (item.type != QByteArray("\xa9" "lyr", 4)) continue;
                Box data;
                if (!nextBox(file, item.start + item.headerSize, item.start + item.size, data) || data.type != "data") return {};
                const qint64 length = data.size - data.headerSize - 8;
                if (length <= 0 || length > maxLyricsBytes || !file.seek(data.start + data.headerSize + 8)) return {};
                return QString::fromUtf8(file.read(length));
            }
            return {};
        }
    }
    return {};
}

// "mm:ss", "mm:ss.xx" or "mm:ss.xxx" -> milliseconds, -1 if the tag is not a timestamp.
qint64 parseTimestamp(const QString &tag)
{
    static const QRegularExpression re(QStringLiteral("^(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?$"));
    const QRegularExpressionMatch m = re.match(tag);
    if (!m.hasMatch()) return -1;
    qint64 ms = m.captured(1).toLongLong() * 60000 + m.captured(2).toLongLong() * 1000;
    const QString fraction = m.captured(3);
    if (!fraction.isEmpty()) ms += (fraction + QStringLiteral("00")).left(3).toLongLong();
    return ms;
}
}

Lyrics parseLyricsText(const QString &input)
{
    Lyrics result;
    QString text = input;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    if (text.startsWith(QChar(0xfeff))) text.remove(0, 1);
    const QStringList rawLines = text.split(QLatin1Char('\n'));
    qint64 offset = 0;
    QStringList plainLines;
    bool anyTimestamp = false;
    for (const QString &raw : rawLines) {
        QString line = raw;
        QVector<qint64> times;
        bool metadata = false;
        while (line.startsWith(QLatin1Char('['))) {
            const int close = line.indexOf(QLatin1Char(']'));
            if (close < 0) break;
            const QString tag = line.mid(1, close - 1);
            const qint64 t = parseTimestamp(tag);
            if (t >= 0) {
                times.append(t);
                line = line.mid(close + 1);
                continue;
            }
            if (times.isEmpty() && tag.startsWith(QLatin1String("offset:"), Qt::CaseInsensitive)) {
                offset = tag.mid(7).trimmed().toLongLong();
                metadata = true;
            } else if (times.isEmpty() && tag.contains(QLatin1Char(':')) && tag.at(0).isLetter()
                       && tag.indexOf(QLatin1Char(':')) <= 3) {
                metadata = true; // [ar:..], [ti:..], [al:..], [by:..], [re:..], [ve:..]
            }
            break; // anything else is lyric text such as "[Chorus]"
        }
        if (metadata) continue;
        line = line.trimmed();
        if (times.isEmpty()) {
            plainLines.append(line);
            continue;
        }
        anyTimestamp = true;
        plainLines.append(line);
        for (qint64 t : times) result.lines.append({qMax<qint64>(0, t + offset), line});
    }
    result.plain = plainLines.join(QLatin1Char('\n')).trimmed();
    if (anyTimestamp) {
        std::stable_sort(result.lines.begin(), result.lines.end(), [](const LyricLine &a, const LyricLine &b) { return a.timeMs < b.timeMs; });
        result.synced = true;
    } else {
        result.lines.clear();
    }
    return result;
}

QString embeddedLyricsText(QIODevice &device, const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("mp3")) return mp3Lyrics(device);
    if (suffix == QLatin1String("flac")) return flacLyrics(device);
    if (suffix == QLatin1String("m4a")) return mp4Lyrics(device, 0, device.size(), 0);
    return {};
}

QStringList lyricsSidecarPaths(const QString &trackPath)
{
    const int dot = trackPath.lastIndexOf(QLatin1Char('.'));
    const int slash = trackPath.lastIndexOf(QLatin1Char('/'));
    const QString base = dot > slash + 1 ? trackPath.left(dot) : trackPath;
    return {base + QStringLiteral(".lrc"), base + QStringLiteral(".txt")};
}

QByteArray lrclibGetUrl(const QString &artist, const QString &title, const QString &album, int durationSeconds)
{
    QUrl url(QStringLiteral("https://lrclib.net/api/get"));
    QUrlQuery query;
    if (!artist.isEmpty()) query.addQueryItem(QStringLiteral("artist_name"), artist);
    if (!title.isEmpty()) query.addQueryItem(QStringLiteral("track_name"), title);
    if (!album.isEmpty()) query.addQueryItem(QStringLiteral("album_name"), album);
    if (durationSeconds > 0) query.addQueryItem(QStringLiteral("duration"), QString::number(durationSeconds));
    url.setQuery(query);
    return url.toEncoded();
}

bool parseLrclibResponse(const QByteArray &json, Lyrics *out)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) return false;
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("instrumental")).toBool()) return false;
    const QString synced = o.value(QStringLiteral("syncedLyrics")).toString();
    if (!synced.trimmed().isEmpty()) {
        const Lyrics parsed = parseLyricsText(synced);
        if (parsed.synced) { *out = parsed; return true; }
    }
    const QString plain = o.value(QStringLiteral("plainLyrics")).toString();
    if (plain.trimmed().isEmpty()) return false;
    *out = parseLyricsText(plain);
    out->synced = false;
    out->lines.clear();
    return !out->isEmpty();
}
