// Plain Qt test of the remote-source helpers that need no network: ffprobe output parsing, safe path
// passing, HTTP Range parsing, stream URL paths, the SQLite track cache and tag reading from a generic device.

#include "ffprobe.h"
#include "httprange.h"
#include "localmusic.h"
#include "trackcache.h"
#include "transcode.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace {
int failures = 0;

void check(bool ok, const char *what, int line)
{
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

void testProbeParsing()
{
    LocalTrack t;
    CHECK(parseProbeLine("{\"format\":{\"filename\":\"/m/a b/Example Artist - Example Song.mp3\",\"duration\":\"213.46\","
                         "\"tags\":{\"TITLE\":\"Example Song\",\"artist\":\"Example Artist\",\"ALBUMARTIST\":\"Compilation Credit\",\"Album\":\"Example Album\",\"track\":\"3/12\",\"DATE\":\"2010-03-15\"}}}\n", &t));
    CHECK(t.path == "/m/a b/Example Artist - Example Song.mp3");
    CHECK(t.title == "Example Song" && t.artist == "Example Artist" && t.album == "Example Album");
    CHECK(t.albumArtist == "Compilation Credit");
    CHECK(t.number == 3 && t.year == 2010);
    CHECK(t.durationSeconds == 213);
    CHECK(parseProbeLine(R"({"streams":[{"codec_name":"alac","sample_rate":"48000"}],"format":{"filename":"/m/track.m4a","bit_rate":"784000"}})", &t));
    CHECK(t.bitrate == 784000 && t.sampleRate == 48000 && t.lossless && t.hasAudioProperties);

    LocalTrack u;
    CHECK(parseProbeLine("{\"format\":{\"filename\":\"/m/no tags.flac\"}}", &u));
    CHECK(u.title == "no tags" && u.artist.isEmpty() && u.number == 0 && u.year == 0);

    LocalTrack v;
    CHECK(parseProbeLine("{\"format\":{\"filename\":\"/m/x.ogg\",\"tags\":{\"album_artist\":\"Band\",\"track\":\"x\"}}}", &v));
    CHECK(v.albumArtist == "Band");
    CHECK(v.artist == "Band" && v.number == 0);

    CHECK(parseProbeLine(R"({"streams":[{"tags":{"title":"Stream song","artist":"Solo","album":"Mix","album artist":"Various Artists"}}],"format":{"filename":"/m/track.opus"}})", &v));
    CHECK(v.title == "Stream song" && v.artist == "Solo" && v.album == "Mix" && v.albumArtist == "Various Artists");

    LocalTrack w;
    CHECK(!parseProbeLine("", &w));
    CHECK(!parseProbeLine("ffprobe: some noise", &w));
    CHECK(!parseProbeLine("{\"format\":{}}", &w));
    CHECK(!parseProbeLine("{\"streams\":[]}", &w));
    // Names with quotes, newlines and unicode survive JSON escaping.
    LocalTrack x;
    CHECK(parseProbeLine("{\"format\":{\"filename\":\"/m/it's \\\"q\\\" \\u00e4.mp3\",\"tags\":{\"title\":\"a\\nb\"}}}", &x));
    CHECK(x.path == QString::fromUtf8("/m/it's \"q\" \xc3\xa4.mp3"));
    CHECK(x.title == "a\nb");
}

void testProbeMusicBrainzIds()
{
    const QString a = "11111111-2222-3333-4444-555555555555", b = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", r = "99999999-8888-7777-6666-555555555555";
    LocalTrack t;
    // Vorbis style keys on the format, ID3/MP4 style keys on the stream; repeated tags arrive joined with ";".
    CHECK(parseProbeLine(QString(R"({"streams":[{"tags":{"MusicBrainz Album Id":"%3"}}],"format":{"filename":"/m/a.flac","tags":{"MUSICBRAINZ_ARTISTID":"%1;%2","MUSICBRAINZ_ALBUMARTISTID":"%2","artist":"X"}}})").arg(a, b, r).toUtf8(), &t));
    CHECK(t.artistMbids == (QStringList{a, b}) && t.albumArtistMbids == QStringList{b} && t.releaseMbid == r);
    LocalTrack u;
    CHECK(parseProbeLine(QString(R"({"format":{"filename":"/m/b.mp3","tags":{"MusicBrainz Artist Id":"%1","MusicBrainz Album Artist Id":"%1","MusicBrainz Album Id":"%2","title":"T"}}})").arg(a, r).toUtf8(), &u));
    CHECK(u.artistMbids == QStringList{a} && u.albumArtistMbids == QStringList{a} && u.releaseMbid == r);
    LocalTrack v;
    CHECK(parseProbeLine(R"({"format":{"filename":"/m/c.mp3","tags":{"MusicBrainz Artist Id":"not an id"}}})", &v));
    CHECK(v.artistMbids.isEmpty() && v.releaseMbid.isEmpty());
    // ffprobe joins repeated tags with ";", which a name may contain too: a probed credit is never split.
    LocalTrack joined;
    CHECK(parseProbeLine(R"({"format":{"filename":"/m/d.flac","tags":{"ARTIST":"Alice;Bob","album_artist":"Earth, Wind & Fire"}}})", &joined));
    CHECK(joined.artist == "Alice;Bob" && joined.artistValues.isEmpty() && joined.albumArtistValues.isEmpty());
    CHECK(ffprobeScanCommand().contains("musicbrainz_artistid") && ffprobeScanCommand().contains("musicbrainz\\ album\\ id"));
}

void testSafePathArguments()
{
    // The command is a constant: no file name can ever become part of it.
    CHECK(ffprobeScanCommand() == ffprobeScanCommand());
    CHECK(!ffprobeScanCommand().contains("$(") || ffprobeScanCommand().contains("\"$1\""));
    QStringList sent;
    const QStringList paths = {"/m/a.mp3", "-rf.mp3", "/m/$(reboot);`id`'\"x.mp3", "/m/new\nline.mp3", QString("/m/nul") + QChar(0) + ".mp3", "rel/b.mp3"};
    const QByteArray data = encodeProbePaths(paths, &sent);
    CHECK(sent.size() == 4);
    CHECK(sent.at(0) == "/m/a.mp3" && sent.at(1) == "./-rf.mp3" && sent.at(3) == "./rel/b.mp3");
    const QList<QByteArray> parts = data.split('\0');
    CHECK(parts.size() == 5 && parts.last().isEmpty()); // 4 paths, each NUL-terminated
    CHECK(parts.at(2) == QByteArray("/m/$(reboot);`id`'\"x.mp3"));
    for (const QString &s : sent) CHECK(!ffprobeScanCommand().contains(s.toUtf8()));
}

void testRanges()
{
    ByteRange r = parseRangeHeader("", 1000);
    CHECK(r.kind == ByteRange::Whole);
    r = parseRangeHeader("bytes=0-99", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 0 && r.end == 99 && r.length() == 100);
    r = parseRangeHeader("bytes=500-", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 500 && r.end == 999);
    r = parseRangeHeader("bytes=900-5000", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 900 && r.end == 999);
    r = parseRangeHeader("bytes=-128", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 872 && r.end == 999);
    r = parseRangeHeader("bytes=-5000", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 0 && r.end == 999);
    r = parseRangeHeader(" Bytes=1-2 ", 1000);
    CHECK(r.kind == ByteRange::Partial && r.start == 1 && r.end == 2);
    CHECK(parseRangeHeader("bytes=1000-", 1000).kind == ByteRange::Unsatisfiable);
    CHECK(parseRangeHeader("bytes=-0", 1000).kind == ByteRange::Unsatisfiable);
    CHECK(parseRangeHeader("bytes=0-0", 0).kind == ByteRange::Unsatisfiable);
    CHECK(parseRangeHeader("bytes=5-2", 1000).kind == ByteRange::Invalid);
    CHECK(parseRangeHeader("bytes=0-1,5-6", 1000).kind == ByteRange::Invalid);
    CHECK(parseRangeHeader("items=0-1", 1000).kind == ByteRange::Invalid);
    CHECK(parseRangeHeader("bytes=abc-", 1000).kind == ByteRange::Invalid);
    CHECK(parseRangeHeader("bytes=-", 1000).kind == ByteRange::Invalid);
    CHECK(parseRangeHeader("bytes=99999999999999999999-", 1000).kind == ByteRange::Invalid);
}

void testStreamPath()
{
    QByteArray token;
    int entry = -1;
    const QByteArray good = "/0123456789abcdef0123456789abcdef/12.mp3";
    CHECK(parseStreamPath(good, &token, &entry) && token == "0123456789abcdef0123456789abcdef" && entry == 12);
    CHECK(parseStreamPath("/0123456789abcdef0123456789abcdef/7", &token, &entry) && entry == 7);
    CHECK(!parseStreamPath("/short/1.mp3", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/../etc", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/1.mp3?x=1", &token, &entry));
    CHECK(!parseStreamPath("/0123456789ABCDEF0123456789abcdef/1.mp3", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/1234567890", &token, &entry)); // 10 digits
    CHECK(parseStreamPath("/0123456789abcdef0123456789abcdef/123456789", &token, &entry) && entry == 123456789);
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/1.abcdef", &token, &entry));   // 6-character extension
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/1.", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdef/1a", &token, &entry));
    CHECK(!parseStreamPath("/0123456789abcdef0123456789abcdeff/1.mp3", &token, &entry));
    CHECK(!parseStreamPath("", &token, &entry));
    CHECK(tokensEqual("abc", "abc") && !tokensEqual("abc", "abd") && !tokensEqual("abc", "abcd"));
}

// Every stream connection thread parses its request path at the same time.
void testStreamPathConcurrent()
{
    std::atomic<int> wrong(0);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&wrong, t]() {
            for (int i = 0; i < 20000; ++i) {
                QByteArray token;
                int entry = -1;
                const int number = (t * 1000 + i) % 100000;
                const QByteArray good = "/0123456789abcdef0123456789abcdef/" + QByteArray::number(number) + ".mp3";
                if (!parseStreamPath(good, &token, &entry) || token != "0123456789abcdef0123456789abcdef" || entry != number) ++wrong;
                if (parseStreamPath("/0123456789ABCDEF0123456789abcdef/1.mp3", &token, &entry)) ++wrong;
            }
        });
    }
    for (std::thread &thread : threads) thread.join();
    CHECK(wrong == 0);
}

void testCache()
{
    TrackCache cache(":memory:");
    CHECK(cache.isOpen());
    LocalTrack a;
    a.path = "/m/a.mp3"; a.title = "A"; a.artist = "X"; a.album = "Y"; a.number = 2; a.size = 10; a.mtime = 20; a.durationSeconds = 33;
    a.year = 2002;
    a.albumArtist = "Compilation Credit";
    a.bitrate = 160000; a.sampleRate = 44100; a.hasAudioProperties = true;
    LocalTrack b = a;
    b.path = "/m/b.mp3"; b.title = "B"; b.year = 0; b.albumArtist.clear();
    CHECK(cache.store("s1", {a, b}));
    CHECK(cache.store("s2", {a}));
    QHash<QString, LocalTrack> loaded = cache.load("s1");
    CHECK(loaded.size() == 2);
    CHECK(loaded.value(a.path).albumArtist == "Compilation Credit" && loaded.value(b.path).albumArtist.isEmpty());
    CHECK(loaded.value(a.path).year == 2002 && !loaded.value(a.path).needsMetadataRefresh);
    CHECK(loaded.value(b.path).year == 0 && !loaded.value(b.path).needsMetadataRefresh);
    CHECK(loaded.value("/m/a.mp3").title == "A" && loaded.value("/m/a.mp3").size == 10 && loaded.value("/m/a.mp3").mtime == 20);
    CHECK(loaded.value("/m/a.mp3").number == 2 && loaded.value("/m/a.mp3").durationSeconds == 33);
    CHECK(loaded.value(a.path).bitrate == 160000 && loaded.value(a.path).sampleRate == 44100 && loaded.value(a.path).hasAudioProperties);
    a.title = "A2";
    CHECK(cache.store("s1", {a}));
    CHECK(cache.load("s1").value("/m/a.mp3").title == "A2" && cache.load("s1").size() == 2);
    CHECK(cache.remove("s1", {"/m/b.mp3"}));
    CHECK(cache.load("s1").size() == 1);
    CHECK(cache.removeSource("s1"));
    CHECK(cache.load("s1").isEmpty() && cache.load("s2").size() == 1);
    // Local files are stored with the empty source id, including the verified fragmented-MP4 duration.
    LocalTrack local = a;
    local.path = "/home/test/Music/frag.m4a"; local.indexedDurationMs = 136988;
    CHECK(cache.store(QString(), {local}));
    CHECK(cache.load(QString()).size() == 1 && cache.load(QString()).value(local.path).indexedDurationMs == 136988);
    CHECK(cache.load("s2").value(a.path).indexedDurationMs == 0);
}

void testCacheMusicBrainzIds()
{
    const QString a = "11111111-2222-3333-4444-555555555555", b = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", r = "99999999-8888-7777-6666-555555555555";
    QTemporaryDir directory;
    const QString path = directory.path() + "/ids.sqlite";
    {
        // A cache from before the ids were read: the rows are complete but have no id column.
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "ids-test");
        db.setDatabaseName(path);
        CHECK(db.open());
        QSqlQuery query(db);
        CHECK(query.exec("CREATE TABLE tracks (source TEXT NOT NULL, path TEXT NOT NULL, size INTEGER, mtime INTEGER, title TEXT, artist TEXT, "
                         "album TEXT, number INTEGER, duration INTEGER, bitrate INTEGER, sampleRate INTEGER, lossless INTEGER, year INTEGER, "
                         "albumArtist TEXT, indexedDurationMs INTEGER, PRIMARY KEY (source, path))"));
        CHECK(query.exec("INSERT INTO tracks VALUES ('s1', '/t.mp3', 400000, 10, 'Title', 'Artist', 'Album', 1, 20, 128000, 44100, 0, 2003, '', 0)"));
    }
    QSqlDatabase::removeDatabase("ids-test");
    {
        TrackCache cache(path);
        CHECK(cache.isOpen());
        LocalTrack t = cache.load("s1").value("/t.mp3");
        CHECK(t.title == "Title" && t.year == 2003 && t.hasAudioProperties);
        // Nothing else is missing, but the file is read again once for the ids.
        CHECK(t.needsMetadataRefresh && !cachedTrackIsCurrent(t, t.size, t.mtime));
        CHECK(t.artistMbids.isEmpty() && t.releaseMbid.isEmpty());
        t.artistMbids = QStringList{a, b};
        t.albumArtistMbids = QStringList{b};
        t.releaseMbid = r;
        CHECK(cache.store("s1", {t}));
        LocalTrack none = t;
        LocalTrack many = t;
        many.path = "/many.mp3"; many.artist = "Zo\xc3\xa9, Yan"; many.artistValues = QStringList{QString::fromUtf8("Zo\xc3\xa9"), "Yan"};
        many.albumArtist = "Left, Right"; many.albumArtistValues = QStringList{"Left", "Right"};
        CHECK(cache.store("s1", {many}));
        none.path = "/none.mp3"; none.artistMbids.clear(); none.albumArtistMbids.clear(); none.releaseMbid.clear();
        CHECK(cache.store("s1", {none}));
    }
    TrackCache again(path);
    const QHash<QString, LocalTrack> loaded = again.load("s1");
    const LocalTrack t = loaded.value("/t.mp3");
    CHECK(t.artistMbids == (QStringList{a, b}) && t.albumArtistMbids == QStringList{b} && t.releaseMbid == r);
    CHECK(!t.needsMetadataRefresh && cachedTrackIsCurrent(t, t.size, t.mtime));
    // A file without ids is read once and then remembered as having none.
    // The separate names of multi-valued credits survive the cache; single names stay single.
    const LocalTrack many = loaded.value("/many.mp3");
    CHECK(many.artistValues == (QStringList{QString::fromUtf8("Zo\xc3\xa9"), "Yan"}) && many.albumArtistValues == (QStringList{"Left", "Right"}));
    CHECK(many.artist == QString::fromUtf8("Zo\xc3\xa9, Yan") && t.artistValues.isEmpty() && t.albumArtistValues.isEmpty());
    const LocalTrack none = loaded.value("/none.mp3");
    CHECK(none.artistMbids.isEmpty() && none.albumArtistMbids.isEmpty() && none.releaseMbid.isEmpty());
    CHECK(!none.needsMetadataRefresh && cachedTrackIsCurrent(none, none.size, none.mtime));
}

void testCacheOpenWhileWriting()
{
    QTemporaryDir dir;
    const QString file = dir.path() + "/library.sqlite";
    TrackCache ready(file);
    CHECK(ready.isOpen());
    {
        QSqlDatabase writer = QSqlDatabase::addDatabase("QSQLITE", "cache-writer");
        writer.setDatabaseName(file);
        CHECK(writer.open());
        QSqlQuery query(writer);
        CHECK(query.exec("BEGIN IMMEDIATE"));
        TrackCache reader(file);
        CHECK(reader.isOpen()); // an up-to-date cache does not need the writer's lock
        CHECK(query.exec("ROLLBACK"));
    }
    QSqlDatabase::removeDatabase("cache-writer");
}

void testCacheMigration()
{
    QTemporaryDir directory;
    const QString path = directory.path() + "/legacy.sqlite";
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "legacy-test");
        db.setDatabaseName(path);
        CHECK(db.open());
        QSqlQuery query(db);
        CHECK(query.exec("CREATE TABLE tracks (source TEXT NOT NULL, path TEXT NOT NULL, size INTEGER, mtime INTEGER, "
                         "title TEXT, artist TEXT, album TEXT, number INTEGER, duration INTEGER, year INTEGER, PRIMARY KEY (source, path))"));
        CHECK(query.exec("INSERT INTO tracks VALUES ('s1', '/t.mp3', 400000, 10, 'Title', 'Artist', 'Album', 1, 20, 2003)"));
    }
    QSqlDatabase::removeDatabase("legacy-test");
    TrackCache cache(path);
    CHECK(cache.isOpen());
    const LocalTrack t = cache.load("s1").value("/t.mp3");
    CHECK(t.title == "Title" && t.bitrate == 160000 && !t.hasAudioProperties);
    CHECK(t.year == 2003 && t.needsMetadataRefresh && t.mtime == 10);
    LocalTrack refreshed = t;
    refreshed.year = 2017;
    CHECK(cache.store("s1", {refreshed}));
    CHECK(cache.load("s1").value(t.path).year == 2017);
    CHECK(!cache.load("s1").value(t.path).needsMetadataRefresh);
}

void testTagsFromGenericDevice()
{
    // ID3v2.3 with title/artist/album/track in a QBuffer: the parsers must work on any seekable device.
    auto frame = [](const char *id, const QByteArray &text) {
        QByteArray payload = QByteArray(1, 3) + text;
        QByteArray f(id, 4);
        const quint32 n = payload.size();
        f += QByteArray(1, char(n >> 24)) + QByteArray(1, char(n >> 16)) + QByteArray(1, char(n >> 8)) + QByteArray(1, char(n));
        f += QByteArray(2, 0) + payload;
        return f;
    };
    const QByteArray frames = frame("TIT2", "Example Song") + frame("TPE1", "Example Artist") + frame("TALB", "Example") + frame("TRCK", "4/10");
    QByteArray tag = "ID3";
    tag += QByteArray("\x03\x00\x00", 3);
    const int n = frames.size();
    tag += QByteArray(1, char((n >> 21) & 0x7f)) + QByteArray(1, char((n >> 14) & 0x7f)) + QByteArray(1, char((n >> 7) & 0x7f)) + QByteArray(1, char(n & 0x7f));
    QByteArray file = tag + frames + QByteArray(2000, 'x');
    QBuffer buffer(&file);
    buffer.open(QIODevice::ReadOnly);
    const LocalTrack t = readTrackFromDevice(buffer, "/remote/Example Artist - Example Song.mp3");
    CHECK(t.title == "Example Song" && t.artist == "Example Artist" && t.album == "Example" && t.number == 4);
    CHECK(isMusicFileName("a/b.FLAC") && !isMusicFileName("cover.jpg"));
}
}

void testTranscodeCommand()
{
    // Quoting is checked against a real POSIX shell: it must print every nasty name back unchanged.
    const QList<QByteArray> names = {"plain.mp3", "it's.mp3", "two words.mp3", "$HOME/$(id)/`id`.mp3", "a\"b\\c;d|e&f>g.mp3",
                                     "-rf.mp3", "line\nbreak.mp3", "'''", "*?[x].mp3", "\xc3\x84 \xc3\xb6.flac", ""};
    for (const QByteArray &name : names) {
        QProcess shell;
        shell.start("/bin/sh", QStringList() << "-c" << "printf %s " + QString::fromUtf8(shellQuote(name)));
        CHECK(shell.waitForFinished(5000));
        CHECK(shell.readAllStandardOutput() == name);
    }
    CHECK(shellQuote("it's") == "'it'\\''s'");

    const QByteArray command = ffmpegTranscodeCommand("/music/it's $(x) `y`.flac", 12.5, 96);
    CHECK(command.contains("exec ffmpeg -nostdin -v error -ss 12.500 -i '/music/it'\\''s $(x) `y`.flac' "
                           "-map 0:a:0 -vn -c:a libopus -b:a 96k -f ogg -"));
    CHECK(!ffmpegTranscodeCommand("/a.mp3", 0, 64).contains("-ss"));
    CHECK(ffmpegTranscodeCommand("-x.mp3", 0, 64).contains("-i './-x.mp3'"));
    CHECK(ffmpegTranscodeCommand("", 0, 64).isEmpty());
    CHECK(ffmpegTranscodeCommand(QString("/a") + QChar(0) + "b", 0, 64).isEmpty());
    CHECK(ffmpegTranscodeCommand("/a.mp3", 0, 0).isEmpty());
    CHECK(opusKbpsForPreset(0) == 64 && opusKbpsForPreset(1) == 96 && opusKbpsForPreset(2) == 128 && opusKbpsForPreset(3) == 256 && opusKbpsForPreset(4) == 320 && opusKbpsForPreset(5) == 0 && opusKbpsForPreset(-1) == 0);
    CHECK(ffmpegTranscodeCommand("/a.flac", 0, 256).contains("-c:a libopus -b:a 256k -f ogg -"));
    CHECK(ffmpegTranscodeCommand("/a.flac", 0, 320).contains("-c:a libopus -b:a 320k -f ogg -"));
    CHECK(originalSmallEnough(320000, 320) && !originalSmallEnough(320000, 256) && !originalSmallEnough(320000, 128)); // a 320 kbps MP3 is small enough at 320
    CHECK(ffmpegCheckCommand().contains("libopus"));
    CHECK(originalSmallEnough(64000, 96) && originalSmallEnough(96000, 96));     // below, equal
    CHECK(!originalSmallEnough(256000, 96) && !originalSmallEnough(0, 96) && !originalSmallEnough(-1, 96)); // above, unknown
    CHECK(originalPassthroughPercent == 110);
    // Each target passes up to 110 % of it (integer bps): just below, at and just above the threshold.
    const struct { int kbps; int thresholdBps; } thresholds[] = {{64, 70400}, {96, 105600}, {128, 140800}, {256, 281600}, {320, 352000}};
    for (const auto &t : thresholds) {
        CHECK(originalSmallEnough(t.thresholdBps - 1, t.kbps));
        CHECK(originalSmallEnough(t.thresholdBps, t.kbps));
        CHECK(!originalSmallEnough(t.thresholdBps + 1, t.kbps));
    }
    CHECK(!originalSmallEnough(160000, 128));                                    // a 160 kbps MP3 is transcoded at 128
    CHECK(originalSmallEnough(320000, 320) && !originalSmallEnough(320000, 256)); // a 320 kbps MP3 stays original at 320, not at 256
    CHECK(!originalSmallEnough(320000, 128) && !originalSmallEnough(1000, 0));

    // Download as MP3: the smallest standard CBR rate that is at least the original's bitrate, 320 at most.
    CHECK(mp3KbpsForOriginal(0) == 320 && mp3KbpsForOriginal(-1) == 320);           // unknown
    CHECK(mp3KbpsForOriginal(1411000) == 320 && mp3KbpsForOriginal(320001) == 320); // lossless and above the MP3 limit
    CHECK(mp3KbpsForOriginal(320000) == 320 && mp3KbpsForOriginal(319999) == 320);
    CHECK(mp3KbpsForOriginal(256000) == 256 && mp3KbpsForOriginal(256001) == 320);
    CHECK(mp3KbpsForOriginal(192000) == 192 && mp3KbpsForOriginal(190500) == 192 && mp3KbpsForOriginal(160001) == 192);
    CHECK(mp3KbpsForOriginal(128000) == 128 && mp3KbpsForOriginal(128001) == 160 && mp3KbpsForOriginal(96000) == 96);
    CHECK(mp3KbpsForOriginal(1) == 32 && mp3KbpsForOriginal(32000) == 32 && mp3KbpsForOriginal(32001) == 40);
    CHECK(mp3KbpsForOriginal(2147483647) == 320);
    for (const int bps : {1, 31999, 64000, 99999, 100000, 128000, 177000, 225000, 319000, 320000, 900000}) {
        const int kbps = mp3KbpsForOriginal(bps);
        CHECK(kbps <= 320 && (bps > 320000 || kbps * 1000 >= bps));
        CHECK(!ffmpegMp3Command("/a.flac", kbps, true).isEmpty());
    }
    CHECK(ffmpegMp3CheckCommand().contains("libmp3lame") && ffmpegMp3CheckCommand().contains("exit 12") && mp3EncoderMissingStatus == 12);
    CHECK(ffmpegMp3CheckCommand().contains("exit 10"));

    const QByteArray mp3 = ffmpegMp3Command("/music/it's $(x) `y`.flac", 320, true);
    CHECK(mp3.contains("exec ffmpeg -nostdin -v error -i '/music/it'\\''s $(x) `y`.flac' -map 0:a:0 "
                       "-map '0:v:0?' -c:v copy -disposition:v:0 attached_pic -map_metadata 0 -map_metadata 0:s:a:0 "
                       "-c:a libmp3lame -b:a 320k -id3v2_version 3 -write_xing 0 -f mp3 -"));
    CHECK(mp3.endsWith(" -f mp3 -") && !mp3.contains("-ss") && !mp3.contains("libopus"));
    const QByteArray plain = ffmpegMp3Command("/a.flac", 128, false);
    CHECK(plain.contains("-map 0:a:0 -vn -map_metadata 0 -map_metadata 0:s:a:0 -c:a libmp3lame -b:a 128k") && !plain.contains("-c:v") && !plain.contains("0:v:0"));
    CHECK(ffmpegMp3Command("-x.flac", 192, true).contains("-i './-x.flac'"));
    CHECK(ffmpegMp3Command("", 192, true).isEmpty());
    CHECK(ffmpegMp3Command(QString("/a") + QChar(0) + "b", 192, true).isEmpty());
    for (const int invalid : {0, -128, 100, 321, 384, 512}) CHECK(ffmpegMp3Command("/a.flac", invalid, true).isEmpty());
    // The name is one shell word for every nasty name: with printf instead of ffmpeg the shell prints one word per line.
    for (const QByteArray &name : names) {
        QByteArray command = ffmpegMp3Command(QString::fromUtf8("/m/" + name), 256, true);
        CHECK(!command.isEmpty());
        command.replace("exec ffmpeg", "printf '[%s]\\n'");
        QProcess shell;
        shell.start("/bin/sh", QStringList() << "-c" << QString::fromUtf8(command));
        CHECK(shell.waitForFinished(5000));
        CHECK(shell.readAllStandardOutput().contains("[-i]\n[/m/" + name + "]\n[-map]\n[0:a:0]\n[-map]\n[0:v:0?]\n[-c:v]\n"));
    }

    CHECK(parseStartSeconds("") == 0);
    CHECK(parseStartSeconds("ss=12.5") == 12.5);
    CHECK(parseStartSeconds("ss=0") == 0);
    CHECK(parseStartSeconds("ss=-1") < 0 && parseStartSeconds("ss=1;id") < 0 && parseStartSeconds("x=1") < 0 && parseStartSeconds("ss=") < 0);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testProbeParsing();
    testProbeMusicBrainzIds();
    testSafePathArguments();
    testRanges();
    testStreamPath();
    testStreamPathConcurrent();
    testCache();
    testCacheMigration();
    testCacheOpenWhileWriting();
    testCacheMusicBrainzIds();
    testTagsFromGenericDevice();
    testTranscodeCommand();
    std::puts(failures ? "FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
