// Plain Qt test of the lyrics and online-lookup helpers that need no internet access: LRC parsing, embedded lyrics in
// ID3/FLAC/MP4, sidecar names, LRCLIB and MusicBrainz request URLs and JSON parsing (fixtures are inline and fictional).

#include "lyricslookup.h"
#include "onlinemeta.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <cstdio>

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

class EventRecorder : public QObject
{
public:
    bool received = false;

protected:
    void customEvent(QEvent *) override { received = true; }
};

// The Qt Quick image reader thread calls httpsGet. Queued events must not run inside the call: a nested event loop
// there ran the next queued cover request inside the online cover lookup, which then waited for itself forever.
// The local server accepts the connection and never answers, so this also checks the timeout.
void testHttpsGetRunsNoQueuedEventsAndTimesOut()
{
    QTcpServer silentServer;
    CHECK(silentServer.listen(QHostAddress::LocalHost));
    EventRecorder recorder;
    QCoreApplication::postEvent(&recorder, new QEvent(QEvent::User));
    QElapsedTimer clock;
    clock.start();
    int status = -1;
    const QByteArray url = "https://127.0.0.1:" + QByteArray::number(silentServer.serverPort()) + "/";
    CHECK(httpsGet(url, &status, 300).isEmpty());
    CHECK(status == 0);
    CHECK(clock.elapsed() < 5000);
    CHECK(!recorder.received);
    QCoreApplication::sendPostedEvents(&recorder);
    CHECK(recorder.received);
}

void testLrc()
{
    const Lyrics l = parseLyricsText(QString(QChar(0xfeff)) + QStringLiteral("[ar:Some Band]\n[ti:Song]\n[offset:+500]\r\n[00:01.50]First line\n[00:05.00][01:02.25]Repeated\n[00:03]Second\n[Chorus]\n\n[00:10.123]  Last  \n"));
    CHECK(l.synced);
    CHECK(l.lines.size() == 5);
    CHECK(l.lines.at(0).timeMs == 2000 && l.lines.at(0).text == "First line");  // offset applied
    CHECK(l.lines.at(1).timeMs == 3500 && l.lines.at(1).text == "Second");     // sorted by time
    CHECK(l.lines.at(2).timeMs == 5500 && l.lines.at(2).text == "Repeated");
    CHECK(l.lines.at(3).timeMs == 10623 && l.lines.at(3).text == "Last");
    CHECK(l.lines.at(4).timeMs == 62750 && l.lines.at(4).text == "Repeated");  // second tag of the same line
    CHECK(!l.plain.contains("Some Band") && l.plain.contains("[Chorus]"));

    const Lyrics clamp = parseLyricsText(QStringLiteral("[offset:-5000]\n[00:01.00]Early"));
    CHECK(clamp.lines.size() == 1 && clamp.lines.first().timeMs == 0);

    const Lyrics plain = parseLyricsText(QStringLiteral("Line one\r\nLine two\n\n[Verse 2]\nLine three\n"));
    CHECK(!plain.synced && plain.lines.isEmpty());
    CHECK(plain.plain == "Line one\nLine two\n\n[Verse 2]\nLine three");

    CHECK(parseLyricsText(QString()).isEmpty());
    CHECK(parseLyricsText(QStringLiteral("  \n \n")).isEmpty());
    // Brackets that are not tags stay lyric text; broken tags don't crash
    const Lyrics odd = parseLyricsText(QStringLiteral("[00:xx]nope\n[12:34\n[99:99.999]late"));
    CHECK(!odd.synced || odd.lines.size() == 1);
}

QByteArray syncSafe(int n)
{
    QByteArray b(4, 0);
    for (int i = 3; i >= 0; --i) { b[i] = char(n & 0x7f); n >>= 7; }
    return b;
}

QByteArray id3Frame(const QByteArray &id, const QByteArray &payload)
{
    return id + syncSafe(payload.size()) + QByteArray(2, 0) + payload;
}

void testEmbedded()
{
    // ID3v2.4 with an APIC frame first and a USLT (UTF-8) after it
    QByteArray uslt = QByteArray(1, 3) + "eng" + QByteArray("desc", 4) + QByteArray(1, 0) + "[00:01.00]Hello\n[00:02.00]World";
    QByteArray tag = id3Frame("APIC", QByteArray(500, 'x')) + id3Frame("USLT", uslt);
    QByteArray file = QByteArray("ID3") + QByteArray("\x04\x00\x00", 3) + syncSafe(tag.size()) + tag + QByteArray(100, 'a');
    QBuffer mp3(&file);
    mp3.open(QIODevice::ReadOnly);
    const QString text = embeddedLyricsText(mp3, "/m/x.mp3");
    CHECK(text.startsWith("[00:01.00]Hello"));
    CHECK(parseLyricsText(text).synced);

    // UTF-16 with BOM, Latin-1 descriptor-less
    QByteArray u16 = QByteArray(1, 1) + "eng" + QByteArray("\xff\xfe", 2) + QByteArray("\0\0", 2) + QByteArray("\xff\xfe", 2) + QByteArray("H\0i\0", 4);
    QByteArray tag16 = id3Frame("USLT", u16);
    QByteArray f16 = QByteArray("ID3") + QByteArray("\x04\x00\x00", 3) + syncSafe(tag16.size()) + tag16;
    QBuffer b16(&f16);
    b16.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(b16, "/m/y.mp3") == "Hi");

    QByteArray none = QByteArray("ID3") + QByteArray("\x04\x00\x00", 3) + syncSafe(0);
    QBuffer noTag(&none);
    noTag.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(noTag, "/m/z.mp3").isEmpty());
    QByteArray truncated = file.left(40);
    QBuffer cut(&truncated);
    cut.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(cut, "/m/z.mp3").isEmpty()); // no crash on truncated data

    // FLAC: STREAMINFO (34 bytes), then a last Vorbis comment block with LYRICS
    auto le32 = [](quint32 v) { QByteArray b(4, 0); for (int i = 0; i < 4; ++i) b[i] = char((v >> (8 * i)) & 0xff); return b; };
    QByteArray comments = le32(3) + "abc" + le32(2);
    const QByteArray c1 = "TITLE=Song", c2 = "lyrics=Plain words\nsecond line";
    comments += le32(c1.size()) + c1 + le32(c2.size()) + c2;
    auto blockHeader = [](bool last, int type, int length) {
        QByteArray h(4, 0);
        h[0] = char((last ? 0x80 : 0) | type);
        h[1] = char((length >> 16) & 0xff); h[2] = char((length >> 8) & 0xff); h[3] = char(length & 0xff);
        return h;
    };
    QByteArray flac = "fLaC" + blockHeader(false, 0, 34) + QByteArray(34, 0) + blockHeader(true, 4, comments.size()) + comments;
    QBuffer fb(&flac);
    fb.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(fb, "/m/a.flac") == "Plain words\nsecond line");

    // MP4: moov/udta/meta/ilst/©lyr/data
    auto box = [](const QByteArray &type, const QByteArray &payload) {
        QByteArray b(4, 0);
        const quint32 size = quint32(payload.size() + 8);
        for (int i = 0; i < 4; ++i) b[i] = char((size >> (8 * (3 - i))) & 0xff);
        return b + type + payload;
    };
    const QByteArray data = box("data", QByteArray("\x00\x00\x00\x01\x00\x00\x00\x00", 8) + "Mp4 words");
    const QByteArray ilst = box("ilst", box(QByteArray("\xa9" "lyr", 4), data));
    const QByteArray meta = box("meta", QByteArray(4, 0) + ilst);
    QByteArray m4a = box("ftyp", "M4A \0\0\0\0") + box("moov", box("udta", meta));
    QBuffer mb(&m4a);
    mb.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(mb, "/m/a.m4a") == "Mp4 words");

    QBuffer ogg(&file);
    ogg.open(QIODevice::ReadOnly);
    CHECK(embeddedLyricsText(ogg, "/m/a.ogg").isEmpty()); // unsupported container: no lyrics, no crash
}

void testSidecars()
{
    CHECK(lyricsSidecarPaths("/m/a b/Song.mp3") == (QStringList{"/m/a b/Song.lrc", "/m/a b/Song.txt"}));
    CHECK(lyricsSidecarPaths("/m/a.b/Song") == (QStringList{"/m/a.b/Song.lrc", "/m/a.b/Song.txt"}));
    CHECK(lyricsSidecarPaths("/m/.hidden") == (QStringList{"/m/.hidden.lrc", "/m/.hidden.txt"}));
}

void testLyricsLookupPrecedence()
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    if (!dir.isValid()) return;
    const QString cache = dir.path() + QStringLiteral("/cache");
    qputenv("XDG_CACHE_HOME", QFile::encodeName(cache));
    const QString lyricsCache = cache + QStringLiteral("/tst_online/lyrics/");
    CHECK(QDir().mkpath(lyricsCache));
    const QString key = QString::fromLatin1(QCryptographicHash::hash("Artist\nSong\nAlbum\n231", QCryptographicHash::Sha1).toHex());
    auto write = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    CHECK(write(lyricsCache + key + ".json", "{\"plainLyrics\":\"Cached lyrics\"}"));
    const QString base = dir.path() + QStringLiteral("/Artist - Song");
    const TrackRef track{{}, base + ".mp3", "Song", "Artist", 0};
    CHECK(write(base + ".lrc", "[00:02.00]Sidecar lyrics"));
    const QByteArray frame = id3Frame("USLT", QByteArray("\x03" "eng\0", 5) + "Embedded lyrics");
    CHECK(write(track.path, QByteArray("ID3\x04\0\0", 6) + syncSafe(frame.size()) + frame));
    auto lookup = [&](const char *origin, const char *text, const char *extension) {
        LyricsThread worker(track, "Album", 231, true);
        worker.start();
        worker.wait();
        CHECK(!worker.askedOnline);
        CHECK(worker.origin == origin && worker.result.plain == text && worker.sidecarExtension == extension);
    };
    lookup("embedded", "Embedded lyrics", "");
    CHECK(write(track.path, "no tags"));
    lookup("sidecar", "Sidecar lyrics", ".lrc");
    CHECK(QFile::remove(base + ".lrc"));
    lookup("online", "Cached lyrics", "");
}

void testLrclib()
{
    const QUrl url = QUrl::fromEncoded(lrclibGetUrl("A & B", "Song: \"x\"", "Album", 215));
    CHECK(url.scheme() == "https" && url.host() == "lrclib.net" && url.path() == "/api/get");
    const QUrlQuery q(url);
    CHECK(q.queryItemValue("artist_name", QUrl::FullyDecoded) == "A & B");
    CHECK(q.queryItemValue("track_name", QUrl::FullyDecoded) == "Song: \"x\"");
    CHECK(q.queryItemValue("album_name") == "Album" && q.queryItemValue("duration") == "215");
    CHECK(!QUrlQuery(QUrl::fromEncoded(lrclibGetUrl("A", "T", "", 0))).hasQueryItem("duration"));
    {
        const QByteArray plus = lrclibGetUrl("A + B", "C+D", "", 0);
        CHECK(!plus.contains('+') && plus.contains("A%20%2B%20B") && plus.contains("C%2BD"));
        const QByteArray mb = musicBrainzSearchUrl("Me + You", "X+Y");
        CHECK(!mb.contains('+') && mb.contains("%2B"));
    }
    CHECK(!QUrlQuery(QUrl::fromEncoded(lrclibGetUrl("A", "T", "", 0))).hasQueryItem("album_name"));

    Lyrics l;
    CHECK(parseLrclibResponse("{\"id\":1,\"instrumental\":false,\"plainLyrics\":\"a\\nb\",\"syncedLyrics\":\"[00:01.00]a\\n[00:02.00]b\"}", &l));
    CHECK(l.synced && l.lines.size() == 2 && l.lines.at(1).timeMs == 2000 && l.plain == "a\nb");
    Lyrics p;
    CHECK(parseLrclibResponse("{\"plainLyrics\":\"just text\",\"syncedLyrics\":null}", &p));
    CHECK(!p.synced && p.plain == "just text");
    Lyrics n;
    CHECK(!parseLrclibResponse("{\"instrumental\":true,\"plainLyrics\":\"x\"}", &n));
    CHECK(!parseLrclibResponse("{\"code\":404,\"name\":\"NotFound\",\"message\":\"Failed to find specified track\"}", &n));
    CHECK(!parseLrclibResponse("", &n) && !parseLrclibResponse("<html>", &n) && !parseLrclibResponse("[]", &n));
    CHECK(!parseLrclibResponse("{\"plainLyrics\":\"   \",\"syncedLyrics\":\"\"}", &n));
}

void testMusicBrainz()
{
    const QUrl url = QUrl::fromEncoded(musicBrainzSearchUrl("The \"Band\"", "Alb\\um"));
    CHECK(url.host() == "musicbrainz.org" && url.path() == "/ws/2/release/");
    const QUrlQuery q(url);
    CHECK(q.queryItemValue("fmt") == "json");
    CHECK(q.queryItemValue("query", QUrl::FullyDecoded) == "release:\"Alb\\\\um\" AND artist:\"The \\\"Band\\\"\"");

    const QByteArray json = "{\"created\":\"2024-01-01T00:00:00Z\",\"count\":4,\"releases\":["
        "{\"id\":\"11111111-2222-3333-4444-555555555555\",\"score\":100,\"title\":\"A\"},"
        "{\"id\":\"not-an-id\",\"score\":100},"
        "{\"id\":\"11111111-2222-3333-4444-555555555555\",\"score\":99},"
        "{\"id\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee\",\"score\":50},"
        "{\"id\":\"AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEF\",\"score\":90},"
        "{\"id\":\"bbbbbbbb-bbbb-cccc-dddd-eeeeeeeeeeee\",\"score\":85}]}";
    const QStringList ids = parseMusicBrainzReleaseIds(json, 2);
    CHECK(ids == (QStringList{"11111111-2222-3333-4444-555555555555", "AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEF"}));
    CHECK(parseMusicBrainzReleaseIds(json, 10).size() == 3);
    CHECK(parseMusicBrainzReleaseIds("", 3).isEmpty() && parseMusicBrainzReleaseIds("{\"releases\":5}", 3).isEmpty());
    CHECK(coverArtFrontUrl("11111111-2222-3333-4444-555555555555") == "https://coverartarchive.org/release/11111111-2222-3333-4444-555555555555/front-250");
    CHECK(coverArtFrontUrl("../../x").isEmpty());
    CHECK(onlineUserAgent().startsWith("Shellbeat/") && onlineUserAgent().endsWith("( https://github.com/jussirantala/harbour-shellbeat )") && !onlineUserAgent().contains('@'));
    // Plain HTTP is refused before any connection is made
    CHECK(httpsGet("http://example.invalid/x").isEmpty());
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // No bearer plugins: Qt's connman bearer thread is still making D-Bus calls when a short test exits, which hung
    // or crashed the exit (QDBusConnection teardown) in about one run of six.
    QCoreApplication::setLibraryPaths(QStringList());
    testLrc();
    testEmbedded();
    testSidecars();
    testLyricsLookupPrecedence();
    testLrclib();
    testMusicBrainz();
    testHttpsGetRunsNoQueuedEventsAndTimesOut();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("tst_online: all checks passed\n");
    return 0;
}
