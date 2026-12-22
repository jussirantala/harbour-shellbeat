#include "transcode.h"

#include <QRegExp>

// Non-interactive SSH shells often lack the user's own bin directories; /usr/bin is added in case PATH is minimal.
static const char remotePathSetup[] = "PATH=\"$HOME/.local/bin:$HOME/bin:$PATH:/usr/bin\"; export PATH; ";

QByteArray shellQuote(const QByteArray &text)
{
    QByteArray quoted = text;
    quoted.replace('\'', "'\\''");
    return "'" + quoted + "'";
}

QByteArray ffmpegCheckCommand()
{
    return QByteArray(remotePathSetup) + "command -v ffmpeg >/dev/null 2>&1 || exit 10; "
           "ffmpeg -hide_banner -v error -encoders 2>/dev/null | grep -q ' libopus ' || exit 11";
}

int opusKbpsForPreset(int preset)
{
    switch (preset) {
    case 0: return 64;
    case 1: return 96;
    case 2: return 128;
    case 3: return 256;
    case 4: return 320;
    }
    return 0;
}

bool originalSmallEnough(int bitrateBps, int opusKbps)
{
    return bitrateBps > 0 && opusKbps > 0 && qint64(bitrateBps) * 100 <= qint64(opusKbps) * 1000 * originalPassthroughPercent;
}

QByteArray ffmpegTranscodeCommand(const QString &path, double startSeconds, int kbps)
{
    if (path.isEmpty() || path.contains(QChar(0)) || kbps < 8 || kbps > 512) return QByteArray();
    const QString sent = path.startsWith(QLatin1Char('/')) ? path : QStringLiteral("./") + path;
    QByteArray command = QByteArray(remotePathSetup) + "exec ffmpeg -nostdin -v error";
    if (startSeconds > 0) command += " -ss " + QByteArray::number(startSeconds, 'f', 3);
    command += " -i " + shellQuote(sent.toUtf8());
    command += " -map 0:a:0 -vn -c:a libopus -b:a " + QByteArray::number(kbps) + "k -f ogg -";
    return command;
}

double parseStartSeconds(const QByteArray &query)
{
    if (query.isEmpty()) return 0;
    const QRegExp pattern(QStringLiteral("^ss=([0-9]{1,6}(\\.[0-9]{1,3})?)$")); // local: QRegExp is not thread-safe
    if (!pattern.exactMatch(QString::fromLatin1(query))) return -1;
    return pattern.cap(1).toDouble();
}
