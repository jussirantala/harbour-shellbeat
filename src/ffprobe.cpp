#include "ffprobe.h"

#include "grouping.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

// Non-interactive SSH shells often lack the user's own bin directories, so add them before looking for ffprobe.
static const char remotePathSetup[] = "PATH=\"$HOME/.local/bin:$HOME/bin:$PATH\"; export PATH; ";

QByteArray ffprobeCheckCommand(const QByteArray &prefix)
{
    return prefix + remotePathSetup + "command -v ffprobe >/dev/null 2>&1";
}

QByteArray ffprobeScanCommand(const QByteArray &prefix)
{
    // ffprobe pretty-prints its JSON over several lines; real newlines inside values are escaped as \n, so
    // deleting raw newlines and ending with one newline gives exactly one line per file.
    return prefix + remotePathSetup + "command -v ffprobe >/dev/null 2>&1 || exit 127; "
           "exec xargs -0 -n 1 sh -c '{ ffprobe -v error -select_streams a:0 -show_entries "
           "stream=codec_name,sample_rate:format=filename,duration,bit_rate:"
           "format_tags=title,artist,album,album_artist,albumartist,album\\ artist,track,date,"
           "musicbrainz_artistid,musicbrainz_albumartistid,musicbrainz_albumid,"
           "musicbrainz\\ artist\\ id,musicbrainz\\ album\\ artist\\ id,musicbrainz\\ album\\ id:"
           "stream_tags=title,artist,album,album_artist,albumartist,album\\ artist,track,date,"
           "musicbrainz_artistid,musicbrainz_albumartistid,musicbrainz_albumid,"
           "musicbrainz\\ artist\\ id,musicbrainz\\ album\\ artist\\ id,musicbrainz\\ album\\ id "
           "-of json \"$1\" </dev/null 2>/dev/null | tr -d \"\\n\"; echo; }' sh";
}

QByteArray encodeProbePaths(const QStringList &paths, QStringList *sentPaths)
{
    QByteArray data;
    for (const QString &path : paths) {
        if (path.isEmpty() || path.contains(QChar(0)) || path.contains(QLatin1Char('\n'))) continue;
        const QString sent = path.startsWith(QLatin1Char('/')) ? path : QStringLiteral("./") + path;
        data += sent.toUtf8();
        data.append('\0');
        if (sentPaths) sentPaths->append(sent);
    }
    return data;
}

namespace {
QString tag(const QJsonObject &tags, const char *name)
{
    for (auto it = tags.begin(); it != tags.end(); ++it) {
        if (it.key().compare(QLatin1String(name), Qt::CaseInsensitive) == 0) return it.value().toString().trimmed();
    }
    return {};
}
}

bool parseProbeLine(const QByteArray &line, LocalTrack *track)
{
    const QJsonDocument document = QJsonDocument::fromJson(line.trimmed());
    const QJsonObject format = document.object().value(QStringLiteral("format")).toObject();
    const QString filename = format.value(QStringLiteral("filename")).toString();
    if (filename.isEmpty()) return false;
    const QJsonArray streams = document.object().value(QStringLiteral("streams")).toArray();
    const QJsonObject stream = streams.isEmpty() ? QJsonObject() : streams.at(0).toObject();
    const QJsonObject formatTags = format.value(QStringLiteral("tags")).toObject();
    const QJsonObject streamTags = stream.value(QStringLiteral("tags")).toObject();
    // Ogg/Opus commonly exposes its Vorbis comments on the selected audio stream.
    const auto readTag = [&](const char *name) {
        const QString value = tag(formatTags, name);
        return value.isEmpty() ? tag(streamTags, name) : value;
    };
    track->path = filename;
    track->title = readTag("title");
    track->artist = readTag("artist");
    track->albumArtist = readTag("album_artist");
    if (track->albumArtist.isEmpty()) track->albumArtist = readTag("albumartist");
    if (track->albumArtist.isEmpty()) track->albumArtist = readTag("album artist");
    if (track->artist.isEmpty()) track->artist = track->albumArtist;
    track->album = readTag("album");
    // ffprobe joins repeated tags with ";", which cannot be part of an id.
    for (const char *name : {"musicbrainz_artistid", "musicbrainz artist id"})
        for (const QString &id : Grouping::musicBrainzIds(readTag(name))) if (!track->artistMbids.contains(id)) track->artistMbids.append(id);
    for (const char *name : {"musicbrainz_albumartistid", "musicbrainz album artist id"})
        for (const QString &id : Grouping::musicBrainzIds(readTag(name))) if (!track->albumArtistMbids.contains(id)) track->albumArtistMbids.append(id);
    for (const char *name : {"musicbrainz_albumid", "musicbrainz album id"}) {
        const QStringList ids = Grouping::musicBrainzIds(readTag(name));
        if (track->releaseMbid.isEmpty() && !ids.isEmpty()) track->releaseMbid = ids.first();
    }
    track->year = parseTagYear(readTag("date"));
    bool ok = false;
    const int number = readTag("track").section(QLatin1Char('/'), 0, 0).trimmed().toInt(&ok);
    track->number = ok && number > 0 && number < 10000 ? number : 0;
    const double duration = format.value(QStringLiteral("duration")).toString().toDouble();
    track->durationSeconds = duration > 0 && duration < 1e6 ? int(duration + 0.5) : 0;
    track->bitrate = qMax(0, format.value(QStringLiteral("bit_rate")).toString().toInt());
    track->sampleRate = qMax(0, stream.value(QStringLiteral("sample_rate")).toString().toInt());
    const QString codec = stream.value(QStringLiteral("codec_name")).toString();
    track->lossless = codec == QStringLiteral("flac") || codec == QStringLiteral("alac") || codec.startsWith(QStringLiteral("pcm_"));
    track->hasAudioProperties = true;
    if (track->title.isEmpty()) track->title = QFileInfo(filename).completeBaseName();
    return true;
}
