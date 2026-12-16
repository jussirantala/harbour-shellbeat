#include "coverart.h"

#include <QFileInfo>
#include <QtEndian>

namespace {
constexpr qint64 maxPictureBytes = 8 * 1024 * 1024;

quint32 be32(const char *p) { return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(p)); }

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

QByteArray apicImage(const QByteArray &frame)
{
    if (frame.size() < 8) return {};
    const int encoding = frame[0];
    int pos = frame.indexOf('\0', 1); // end of the MIME type (always Latin-1)
    if (pos < 0) return {};
    pos += 2; // picture type byte
    if (pos >= frame.size()) return {};
    if (encoding == 1 || encoding == 2) { // UTF-16 description ends with a double NUL at an even offset
        while (pos + 1 < frame.size() && !(frame[pos] == 0 && frame[pos + 1] == 0)) pos += 2;
        pos += 2;
    } else {
        pos = frame.indexOf('\0', pos);
        if (pos < 0) return {};
        ++pos;
    }
    return pos < frame.size() ? frame.mid(pos) : QByteArray();
}

QByteArray mp3Picture(QIODevice &file)
{
    const QByteArray header = file.read(10);
    if (header.size() != 10 || !header.startsWith("ID3")) return {};
    const int version = header[3];
    const int size = syncSafe(header.constData() + 6);
    if ((version != 3 && version != 4) || size <= 0 || (header[5] & 0x80)) return {};
    qint64 pos = 10;
    if (header[5] & 0x40) { // extended header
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
        if (frameHeader.startsWith("APIC") && !frameHeader[9] && length <= maxPictureBytes) {
            const QByteArray image = apicImage(file.read(length));
            if (!image.isEmpty()) return image;
        }
        pos += length;
    }
    return {};
}

QByteArray flacPicture(QIODevice &file)
{
    if (file.read(4) != "fLaC") return {};
    while (true) {
        const QByteArray header = file.read(4);
        if (header.size() != 4) return {};
        const quint32 packed = be32(header.constData());
        const int type = (packed >> 24) & 127;
        const qint64 length = packed & 0xffffff;
        if (length > file.size() - file.pos()) return {};
        if (type == 6 && length <= maxPictureBytes) {
            const QByteArray block = file.read(length);
            int pos = 4; // picture type
            auto take = [&](qint64 &out) {
                if (block.size() - pos < 4) return false;
                out = be32(block.constData() + pos);
                pos += 4;
                return true;
            };
            qint64 mimeLength = 0, descLength = 0, dataLength = 0;
            if (!take(mimeLength) || mimeLength > block.size() - pos) return {};
            pos += mimeLength;
            if (!take(descLength) || descLength > block.size() - pos) return {};
            pos += descLength + 16; // width, height, depth, colours
            if (!take(dataLength) || dataLength > block.size() - pos) return {};
            return block.mid(pos, dataLength);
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

QByteArray mp4Picture(QIODevice &file, qint64 pos, qint64 end, int depth)
{
    Box box;
    for (; nextBox(file, pos, end, box); pos += box.size) {
        const qint64 inner = box.start + box.headerSize;
        if (depth == 0 && box.type != "moov") continue;
        if ((box.type == "moov" || box.type == "udta") && depth < 3) {
            const QByteArray found = mp4Picture(file, inner, box.start + box.size, depth + 1);
            if (!found.isEmpty()) return found;
        } else if (box.type == "meta" && depth < 3) {
            const QByteArray found = mp4Picture(file, inner + 4, box.start + box.size, depth + 1);
            if (!found.isEmpty()) return found;
        } else if (box.type == "ilst") {
            Box item;
            const qint64 itemsEnd = box.start + box.size;
            for (qint64 at = inner; nextBox(file, at, itemsEnd, item); at += item.size) {
                if (item.type != "covr") continue;
                Box data;
                if (!nextBox(file, item.start + item.headerSize, item.start + item.size, data) || data.type != "data") return {};
                const qint64 length = data.size - data.headerSize - 8;
                if (length <= 0 || length > maxPictureBytes || !file.seek(data.start + data.headerSize + 8)) return {};
                return file.read(length);
            }
            return {};
        }
    }
    return {};
}
}

QByteArray embeddedPicture(QIODevice &device, const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "mp3" || suffix == "aac") return mp3Picture(device);
    if (suffix == "flac") return flacPicture(device);
    if (suffix == "m4a") return mp4Picture(device, 0, device.size(), 0);
    return {};
}

QStringList folderCoverNames()
{
    return {QStringLiteral("cover.jpg"), QStringLiteral("folder.jpg"), QStringLiteral("front.jpg"), QStringLiteral("albumart.jpg"),
            QStringLiteral("cover.png"), QStringLiteral("folder.png"), QStringLiteral("front.png"), QStringLiteral("cover.jpeg"), QStringLiteral("folder.jpeg")};
}
