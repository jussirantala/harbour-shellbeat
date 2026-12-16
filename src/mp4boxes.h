#pragma once

#include <QIODevice>
#include <QtEndian>

struct Mp4Box {
    qint64 start = 0, headerSize = 0, size = 0;
    QByteArray type;
};

// One read budget per traversal, including nested boxes, to bound work on junk
// files made of small boxes (each seek may require a round trip over SFTP).
class Mp4BoxReader
{
public:
    explicit Mp4BoxReader(QIODevice &device) : m_device(device), m_end(device.size()) {}

    bool next(qint64 pos, qint64 end, Mp4Box &box)
    {
        if (m_remaining == 0 || pos < 0 || end > m_end || pos > end || end - pos < 8) return false;
        --m_remaining;
        if (!m_device.seek(pos)) return false;
        const QByteArray header = m_device.read(8);
        if (header.size() != 8) return false;
        qint64 headerSize = 8;
        quint64 size = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(header.constData()));
        if (size == 1) {
            headerSize = 16;
            if (end - pos < headerSize) return false;
            const QByteArray large = m_device.read(8);
            if (large.size() != 8) return false;
            size = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(large.constData()));
        } else if (size == 0) {
            size = quint64(end - pos);
        }
        if (size < quint64(headerSize) || size > quint64(end - pos)) return false;
        box.start = pos;
        box.headerSize = headerSize;
        box.size = qint64(size);
        box.type = header.mid(4, 4);
        return true;
    }

private:
    QIODevice &m_device;
    const qint64 m_end;
    int m_remaining = 4096;
};

inline bool isMp4AudioFile(const QString &suffix)
{
    return suffix == QLatin1String("m4a") || suffix == QLatin1String("alac");
}

// Fragmented MP4 still needs an initialization box; standalone media segments
// can't be played. This is a preflight check, not a decoder or full validator.
inline bool hasMp4Initialization(QIODevice &device)
{
    Mp4BoxReader reader(device);
    const qint64 end = device.size();
    Mp4Box box;
    for (qint64 pos = 0; reader.next(pos, end, box); pos += box.size) {
        if (box.type == "moov" && box.size > box.headerSize) return true;
    }
    return false;
}
