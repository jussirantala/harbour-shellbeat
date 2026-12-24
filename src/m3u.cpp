#include "m3u.h"

#include <QUrl>

namespace {
QString oneLine(const QString &text)
{
    QString result;
    for (QChar c : text) result.append(c.unicode() < 0x20 || c.unicode() == 0x7f || c == QChar(0x2028) || c == QChar(0x2029) ? QLatin1Char(' ') : c);
    return result.trimmed();
}
bool hasLineBreak(const QString &text)
{
    return text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r')) || text.contains(QChar(0x2028)) || text.contains(QChar(0x2029));
}
}

QString sftpUri(const QString &host, int port, const QString &path)
{
    QString uri = QStringLiteral("sftp://") + (host.contains(QLatin1Char(':')) ? QLatin1Char('[') + QString(host).replace(QLatin1Char('%'), QStringLiteral("%25")) + QLatin1Char(']') : host);
    if (port != 22 && port > 0) uri += QLatin1Char(':') + QString::number(port);
    const QString absolute = path.startsWith(QLatin1Char('/')) ? path : QLatin1Char('/') + path;
    uri += QString::fromLatin1(QUrl::toPercentEncoding(absolute, "/"));
    return uri;
}

QByteArray buildM3u8(const QVector<M3uEntry> &entries)
{
    QString text = QStringLiteral("#EXTM3U\n");
    for (const M3uEntry &entry : entries) {
        if (entry.location.isEmpty() || hasLineBreak(entry.location)) continue;
        const QString artist = oneLine(entry.artist);
        const QString title = oneLine(entry.title);
        QString display = title;
        if (!artist.isEmpty()) display = title.isEmpty() ? artist : artist + QStringLiteral(" - ") + title;
        text += QStringLiteral("#EXTINF:%1,%2\n").arg(entry.durationSeconds > 0 ? entry.durationSeconds : -1).arg(display);
        text += entry.location + QLatin1Char('\n');
    }
    return text.toUtf8();
}

QString m3uFileName(const QString &playlistName)
{
    QString name;
    for (QChar c : playlistName) {
        const bool bad = c.unicode() < 0x20 || c.unicode() == 0x7f || QStringLiteral("/\\:*?\"<>|").contains(c);
        name.append(bad ? QLatin1Char('_') : c);
    }
    name = name.trimmed();
    while (name.startsWith(QLatin1Char('.'))) name.remove(0, 1);
    name = name.left(100).trimmed();
    if (name.isEmpty()) name = QStringLiteral("playlist");
    return name + QStringLiteral(".m3u8");
}
