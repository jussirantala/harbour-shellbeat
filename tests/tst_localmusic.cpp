// Plain Qt Core test of the local tag readers and library grouping.
// Fixtures are generated at run time in a temporary directory; no audio is committed.
// Usage: tst_localmusic            run the tests
//        tst_localmusic scan DIR   print what the scanner finds below DIR (read-only)

#include "localmusic.h"
#include "grouping.h"
#include "queuestate.h"
#include "coverart.h"
#include "lyrics.h"
#include "mp4boxes.h"

#include <QBuffer>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>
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

QByteArray syncsafe(int n)
{
    QByteArray b(4, 0);
    for (int i = 3; i >= 0; --i) { b[i] = n & 0x7f; n >>= 7; }
    return b;
}

QByteArray be32(quint32 n)
{
    QByteArray b(4, 0);
    for (int i = 3; i >= 0; --i) { b[i] = char(n & 0xff); n >>= 8; }
    return b;
}

QByteArray le32(quint32 n)
{
    QByteArray b(4, 0);
    for (int i = 0; i < 4; ++i) { b[i] = char(n & 0xff); n >>= 8; }
    return b;
}

QByteArray frame(const char *id, const QByteArray &text, bool v24, char encoding = 3)
{
    const QByteArray body = QByteArray(1, encoding) + text;
    return QByteArray(id, 4) + (v24 ? syncsafe(body.size()) : be32(body.size())) + QByteArray(2, 0) + body;
}

QByteArray id3(int version, const QList<QByteArray> &frames)
{
    QByteArray all;
    for (const QByteArray &f : frames) all += f;
    QByteArray tag = QByteArray("ID3") + char(version) + char(0) + char(0) + syncsafe(all.size()) + all;
    return tag + QByteArray(64, 0x55); // stand-in audio payload
}

QByteArray vorbisBlock(const QList<QByteArray> &comments)
{
    const QByteArray vendor = "test";
    QByteArray b = le32(vendor.size()) + vendor + le32(comments.size());
    for (const QByteArray &c : comments) b += le32(c.size()) + c;
    return b;
}

QByteArray flac(const QByteArray &vorbis, bool streamInfoFirst = true)
{
    QByteArray out("fLaC");
    const QByteArray info(34, 0);
    if (streamInfoFirst) out += be32(34) + info; // STREAMINFO block, type 0, not last
    out += char(0x80 | 4) + be32(vorbis.size()).mid(1) + vorbis;
    return out + QByteArray(32, 0x11);
}


QByteArray mp4Box(const QByteArray &type, const QByteArray &payload)
{
    return be32(8 + payload.size()) + type + payload;
}

QByteArray mp4Text(const QByteArray &type, const QByteArray &text)
{
    return mp4Box(type, mp4Box("data", be32(1) + be32(0) + text));
}

QByteArray mp4(const QByteArray &items, bool moovFirst)
{
    const QByteArray ilst = mp4Box("ilst", items);
    const QByteArray meta = mp4Box("meta", be32(0) + mp4Box("hdlr", QByteArray(24, 0)) + ilst);
    const QByteArray moov = mp4Box("moov", mp4Box("mvhd", QByteArray(100, 0)) + mp4Box("udta", meta));
    const QByteArray ftyp = mp4Box("ftyp", "M4A \0\0\0\0M4A isom");
    const QByteArray mdat = mp4Box("mdat", QByteArray(4096, 0x33));
    return moovFirst ? ftyp + moov + mdat : ftyp + mdat + moov;
}

QByteArray oggPage(const QByteArray &packet, quint8 flags, quint32 sequence, bool continued = false)
{
    // One page holding the given bytes; the last lacing value < 255 ends the packet unless the packet continues.
    QByteArray table;
    int left = packet.size();
    while (left >= 255) { table += char(255); left -= 255; }
    if (!continued) table += char(left);
    else if (left) table += char(left);
    return QByteArray("OggS") + char(0) + char(flags) + QByteArray(8, 0) + le32(1) + le32(sequence) + le32(0)
           + char(table.size()) + table + packet;
}

QByteArray opus(const QByteArray &comments)
{
    return oggPage("OpusHead\1\2\0\0\x80\xbb\0\0\0\0\0", 2, 0) + oggPage("OpusTags" + comments, 0, 1) + oggPage(QByteArray(20, 0x22), 4, 2);
}

QByteArray vorbisOgg(const QByteArray &comments)
{
    return oggPage(QByteArray("\x01vorbis") + QByteArray(23, 0), 2, 0) + oggPage(QByteArray("\x03vorbis") + comments + char(1), 0, 1);
}

QString write(const QDir &dir, const QString &name, const QByteArray &data)
{
    dir.mkpath(QStringLiteral("."));
    const QString path = dir.filePath(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) std::fprintf(stderr, "cannot write %s\n", qPrintable(path));
    return path;
}

void testId3v23Latin1AndUtf16(const QDir &d)
{
    const QString path = write(d, "a.mp3", id3(3, {frame("TIT2", "Caf\xe9", false, 0), frame("TPE1", QByteArray("\xff\xfeZ\0e\0", 6), false, 1), frame("TALB", "Alb", false, 0), frame("TYER", "1998", false, 0)}));
    const LocalTrack t = readLocalTrack(path);
    CHECK(t.title == QString::fromUtf8("Caf\xc3\xa9"));
    CHECK(t.artist == "Ze");
    CHECK(t.album == "Alb" && t.year == 1998);
}

void testId3v24Utf8(const QDir &d)
{
    const QString path = write(d, "b.mp3", id3(4, {frame("TIT2", QString::fromUtf8("\xc3\xa4iti").toUtf8(), true), frame("TPE1", "Band", true), frame("TALB", "Rec", true), frame("TDRC", "2024-12-17", true)}));
    const LocalTrack t = readLocalTrack(path);
    CHECK(t.title == QString::fromUtf8("\xc3\xa4iti"));
    CHECK(t.artist == "Band");
    CHECK(t.album == "Rec" && t.year == 2024);
}

void testId3v1Fallback(const QDir &d)
{
    QByteArray v1("TAG");
    auto field = [](const char *s) { return QByteArray(s).leftJustified(30, 0, true); };
    v1 += field("Old Title") + field("Old Artist") + field("Old Album") + QByteArray(4 + 30 + 1, 0);
    const QString path = write(d, "c.mp3", QByteArray(500, 0x42) + v1);
    const LocalTrack t = readLocalTrack(path);
    CHECK(t.title == "Old Title" && t.artist == "Old Artist" && t.album == "Old Album");
}

void testTitleOnlyAndGarbage(const QDir &d)
{
    LocalTrack t = readLocalTrack(write(d, "titleonly.mp3", id3(3, {frame("TIT2", "Only", false, 0)})));
    CHECK(t.title == "Only" && t.artist.isEmpty() && t.album.isEmpty());
    t = readLocalTrack(write(d, "No Tags.mp3", QByteArray(300, 0x42)));
    CHECK(t.title == "No Tags" && t.artist.isEmpty());
    // Truncated/oversized frame length must not crash or read past the tag.
    QByteArray bad = id3(3, {frame("TIT2", "Zed", false, 0)});
    bad.replace(14, 4, be32(0x7fffffff));
    t = readLocalTrack(write(d, "bad.mp3", bad));
    CHECK(t.title == "bad");
    t = readLocalTrack(write(d, "short.mp3", QByteArray("ID3\x03")));
    CHECK(t.title == "short");
}

void testFlac(const QDir &d)
{
    LocalTrack t = readLocalTrack(write(d, "f.flac", flac(vorbisBlock({"title=Song", "ARTIST=Singer", "Album=Disc", "date=2001"}))));
    CHECK(t.title == "Song" && t.artist == "Singer" && t.album == "Disc" && t.year == 2001);
    t = readLocalTrack(write(d, "g.flac", flac(vorbisBlock({"GENRE=x", "DATE=not a date"}))));
    CHECK(t.title == "g" && t.artist.isEmpty() && t.year == 0);
    // Vorbis comment count larger than data must be rejected safely.
    QByteArray block = vorbisBlock({"TITLE=X"});
    block.replace(8, 4, le32(0x7fffffff));
    t = readLocalTrack(write(d, "h.flac", flac(block)));
    CHECK(t.title == "h");
}

// Real encoder output; skipped when gst-launch-1.0 or flacenc is missing.
void testGstreamerFlac(const QDir &d)
{
    const QString path = d.filePath("gst.flac");
    QProcess gst;
    gst.start("gst-launch-1.0", {"-q", "audiotestsrc", "num-buffers=20", "!", "taginject", "tags=title=GstSong,artist=GstArtist,album=GstAlbum",
                                 "!", "audioconvert", "!", "flacenc", "!", "filesink", "location=" + path});
    if (!gst.waitForFinished(20000) || gst.exitCode() != 0 || !QFileInfo::exists(path)) {
        std::puts("skipped gstreamer fixture");
        return;
    }
    const LocalTrack t = readLocalTrack(path);
    CHECK(t.title == "GstSong" && t.artist == "GstArtist" && t.album == "GstAlbum");
}

void testGrouping(const QDir &d)
{
    const QDir lib(d.filePath("lib"));
    write(lib, "1.mp3", id3(3, {frame("TIT2", "Beta", false, 0), frame("TPE1", "zed", false, 0), frame("TALB", "Two", false, 0)}));
    write(lib, "sub/2.mp3", id3(3, {frame("TIT2", "alpha", false, 0), frame("TPE1", "zed", false, 0), frame("TALB", "Two", false, 0)}));
    write(lib, "sub/3.flac", flac(vorbisBlock({"TITLE=One", "ARTIST=Abba", "ALBUM=Gold"})));
    write(lib, "sub/4.flac", flac(vorbisBlock({"TITLE=NoAlbum", "ARTIST=Abba"})));
    write(lib, "untagged.mp3", QByteArray(200, 0x42));
    write(lib, "notes.txt", "ignored");
    const LocalScan scan = scanLocalMusic({lib.path(), d.filePath("missing")});
    CHECK(scan.tracks.size() == 5);
    CHECK(scan.unavailableFolders == 1);
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.keysForArtist("Abba").size() == 2);
    CHECK(index.keysForArtist("").size() == 1);
    // The same artist and album title in two folders is one album.
    const QStringList zed = index.keysForArtist("zed");
    CHECK(zed.size() == 1 && index.rows(zed.first()).size() == 2);
    const QVector<int> unknown = index.rows(index.keysForArtist("").value(0));
    CHECK(unknown.size() == 1 && scan.tracks.at(unknown[0]).title == "untagged");
    // A second scan of the same folder twice does not duplicate tracks.
    CHECK(scanLocalMusic({lib.path(), lib.path()}).tracks.size() == 5);
    // Unchanged files come from the cache; a changed size or modification time reads the file again.
    {
        const QString one = QDir(lib.path()).filePath("sub/2.mp3");
        const LocalScan first = scanLocalMusic({lib.path()});
        QHash<QString, LocalTrack> cached;
        for (const LocalTrack &t : first.tracks) cached.insert(t.path, t);
        CHECK(first.tracks.at(0).size > 0 && first.tracks.at(0).mtime > 0);
        const QString oneCanonical = QFileInfo(one).canonicalFilePath();
        CHECK(cached.contains(oneCanonical));
        cached[oneCanonical].title = "Cached title";
        CHECK(cachedTrackIsCurrent(cached[oneCanonical], cached[oneCanonical].size, cached[oneCanonical].mtime));
        const auto titleOf = [&](const LocalScan &scan) {
            for (const LocalTrack &t : scan.tracks) { if (t.path == oneCanonical) return t.title; }
            return QString();
        };
        CHECK(titleOf(scanLocalMusic({lib.path()}, nullptr, &cached)) == "Cached title");
        cached[oneCanonical].mtime -= 5; // the file changed since it was cached
        CHECK(!cachedTrackIsCurrent(cached[oneCanonical], cached[oneCanonical].size, first.tracks.at(0).mtime));
        CHECK(titleOf(scanLocalMusic({lib.path()}, nullptr, &cached)) == "alpha");
        cached[oneCanonical].mtime += 5;
        cached[oneCanonical].size += 1;
        CHECK(titleOf(scanLocalMusic({lib.path()}, nullptr, &cached)) == "alpha");
        // A cache row from before MusicBrainz ids were read is read once more, although the file is unchanged.
        cached[oneCanonical].size -= 1;
        cached[oneCanonical].needsMetadataRefresh = true;
        CHECK(!cachedTrackIsCurrent(cached[oneCanonical], cached[oneCanonical].size, cached[oneCanonical].mtime));
        CHECK(titleOf(scanLocalMusic({lib.path()}, nullptr, &cached)) == "alpha");
    }
    // A cancelled scan stops without reading anything.
    std::atomic_bool cancelled(true);
    CHECK(scanLocalMusic({lib.path()}, &cancelled).tracks.isEmpty());
    cancelled = false;
    CHECK(scanLocalMusic({lib.path()}, &cancelled).tracks.size() == 5);
}


void testTrackNumbers(const QDir &d)
{
    LocalTrack t = readLocalTrack(write(d, "n1.mp3", id3(3, {frame("TIT2", "T", false, 0), frame("TRCK", "7/12", false, 0)})));
    CHECK(t.number == 7);
    t = readLocalTrack(write(d, "n2.mp3", id3(4, {frame("TRCK", "03", true)})));
    CHECK(t.number == 3);
    t = readLocalTrack(write(d, "n3.mp3", id3(3, {frame("TRCK", "x", false, 0)})));
    CHECK(t.number == 0);
    QByteArray v1("TAG");
    auto field = [](const char *s) { return QByteArray(s).leftJustified(30, 0, true); };
    v1 += field("A") + field("B") + field("C") + QByteArray(4, 0) + field("") .left(28) + QByteArray(1, 0) + char(9) + char(0);
    t = readLocalTrack(write(d, "n4.mp3", QByteArray(300, 0x42) + v1));
    CHECK(t.title == "A" && t.number == 9);
    t = readLocalTrack(write(d, "n5.flac", flac(vorbisBlock({"TITLE=V", "TRACKNUMBER=4/10"}))));
    CHECK(t.number == 4);
}

void testIndexedMp4Duration(const QDir &d)
{
    const QByteArray moov = mp4Box("moov", mp4Box("mvhd", QByteArray(12, 0) + be32(1000) + be32(10000)));
    const QByteArray fragment = mp4Box("moof", mp4Box("traf", {})) + mp4Box("mdat", "audio");
    const auto segment = [&](quint32 start, quint32 duration) {
        return mp4Box("styp", "msdh") + mp4Box("sidx", be32(0x01000000) + be32(1) + be32(1000)
                      + be32(0) + be32(start) + QByteArray(8, 0) + be32(1) + be32(fragment.size())
                      + be32(duration) + be32(0)) + fragment;
    };
    const QByteArray first = segment(0, 10007), second = segment(10007, 14981);
    LocalTrack track = readLocalTrack(write(d, "indexed.m4a", moov + first + second));
    CHECK(track.indexedDurationMs == 24988 && track.durationSeconds == 25);

    track = readLocalTrack(write(d, "indexed-short.m4a", moov + segment(0, 230)));
    CHECK(track.indexedDurationMs == 230 && track.durationSeconds == 0);

    const QList<QByteArray> incomplete{first + second.left(second.size() - 1), first + segment(10008, 14981), first + fragment};
    for (const QByteArray &segments : incomplete) {
        track = readLocalTrack(write(d, "indexed-incomplete.m4a", moov + segments));
        CHECK(track.indexedDurationMs == 0 && track.durationSeconds == 10);
    }
    track = readLocalTrack(write(d, "indexed-no-init.m4a", first + second));
    CHECK(track.indexedDurationMs == 0 && track.durationSeconds == 0);
}

void testMp4(const QDir &d)
{
    const QByteArray trkn = mp4Box("trkn", mp4Box("data", be32(0) + be32(0) + QByteArray("\0\0\0\5\0\x0c\0\0", 8)));
    const QByteArray items = mp4Text("\xa9" "nam", "M4A Song") + mp4Text("\xa9" "ART", "M4A Artist") + mp4Text("\xa9" "alb", QString::fromUtf8("\xc3\xa4lbum").toUtf8()) + mp4Text("\xa9" "day", "2012-01-19") + trkn;
    for (bool moovFirst : {true, false}) {
        const LocalTrack t = readLocalTrack(write(d, moovFirst ? "first.m4a" : "last.m4a", mp4(items, moovFirst)));
        CHECK(t.title == "M4A Song" && t.artist == "M4A Artist" && t.album == QString::fromUtf8("\xc3\xa4lbum") && t.number == 5 && t.year == 2012);
    }
    // album-artist is used when there is no (c)ART
    LocalTrack t = readLocalTrack(write(d, "aa.m4a", mp4(mp4Text("aART", "Album Artist"), true)));
    CHECK(t.artist == "Album Artist" && t.title == "aa");
    // No tags and corrupt boxes: file name title, no crash.
    t = readLocalTrack(write(d, "plain.m4a", QByteArray(300, 0x42)));
    CHECK(t.title == "plain" && t.artist.isEmpty());
    QByteArray bad = mp4(items, true);
    bad.replace(bad.indexOf("moov") - 4, 4, be32(0x7fffffff));
    t = readLocalTrack(write(d, "bad.m4a", bad));
    CHECK(t.title == "bad");
    bad = mp4(items, true);
    bad.replace(bad.indexOf("ilst") - 4, 4, be32(3));
    t = readLocalTrack(write(d, "bad2.m4a", bad));
    CHECK(t.title == "bad2");
}

void testMalformedMedia(const QDir &d)
{
    const QByteArray segments = (mp4Box("styp", "msdh") + mp4Box("sidx", QByteArray(20, 0))
                                 + mp4Box("moof", mp4Box("traf", {})) + mp4Box("mdat", QByteArray(128, 0))).repeated(16);
    CHECK(d.mkdir("malformed"));
    const QDir fixtures(d.filePath("malformed"));
    const QString segmentPath = write(fixtures, "segments.m4a", segments);
    const LocalScan scan = scanLocalMusic({fixtures.path()});
    CHECK(scan.tracks.size() == 1 && scan.tracks.first().title == "segments" && scan.tracks.first().durationSeconds == 0);

    const QByteArray items = mp4Text("\xa9" "nam", "Tagged") + mp4Text("covr", "image") + mp4Text("\xa9" "lyr", "lyric");
    const QByteArray moov = mp4Box("moov", mp4Box("udta", mp4Box("meta", be32(0) + mp4Box("ilst", items))));
    const QByteArray longHeader = be32(1) + "moov";
    QByteArray nested = moov;
    for (int i = 0; i < 128; ++i) nested = mp4Box("moov", nested);
    const QList<QByteArray> badMp4 = {segments, segments.left(segments.size() - 1), longHeader + QByteArray(4, 0),
        longHeader + QByteArray(8, char(255)), longHeader + be32(0) + be32(15), be32(7) + "moov",
        mp4Box("moov", mp4Box("meta", "abc")), nested, mp4Box("free", {}).repeated(4097) + moov};
    for (const QByteArray &bytes : badMp4) {
        QBuffer file;
        file.setData(bytes);
        CHECK(file.open(QIODevice::ReadOnly));
        CHECK(readTrackFromDevice(file, segmentPath).title == "segments");
        CHECK(embeddedPicture(file, segmentPath).isEmpty());
        CHECK(embeddedLyricsText(file, segmentPath).isEmpty());
    }
    for (const QByteArray &header : {be32(0) + "moov", longHeader + be32(0) + be32(moov.size() + 8)}) {
        QBuffer file;
        file.setData(header + moov.mid(8));
        CHECK(file.open(QIODevice::ReadOnly));
        CHECK(hasMp4Initialization(file));
        CHECK(readTrackFromDevice(file, "valid.m4a").title == "Tagged");
        CHECK(embeddedPicture(file, "valid.m4a") == "image");
        CHECK(embeddedLyricsText(file, "valid.m4a") == "lyric");
    }
    QFile segmentFile(segmentPath);
    CHECK(segmentFile.open(QIODevice::ReadOnly) && !hasMp4Initialization(segmentFile));

    const QList<QPair<QString, QByteArray>> seeds = {{"test.m4a", moov},
        {"test.mp3", id3(3, {frame("TIT2", "Title", false), frame("APIC", "invalid picture", false)})},
        {"test.flac", flac(vorbisBlock({"TITLE=Title", "LYRICS=Text"}))},
        {"test.ogg", vorbisOgg(vorbisBlock({"TITLE=Title"}))}};
    for (const auto &seed : seeds) {
        for (int i = 0; i < seed.second.size(); ++i) {
            for (bool truncate : {false, true}) {
                QByteArray bytes = truncate ? seed.second.left(i) : seed.second;
                if (!truncate) bytes[i] = char(255 ^ uchar(bytes[i]));
                QBuffer file(&bytes);
                CHECK(file.open(QIODevice::ReadOnly));
                CHECK(!readTrackFromDevice(file, seed.first).title.isEmpty());
                embeddedPicture(file, seed.first);
                embeddedLyricsText(file, seed.first);
            }
        }
    }
}

void testOgg(const QDir &d)
{
    const QByteArray comments = vorbisBlock({"TITLE=Opus Song", "artist=Opus Artist", "ALBUM=Opus Album", "TRACKNUMBER=2"});
    LocalTrack t = readLocalTrack(write(d, "o.opus", opus(comments)));
    CHECK(t.title == "Opus Song" && t.artist == "Opus Artist" && t.album == "Opus Album" && t.number == 2);
    t = readLocalTrack(write(d, "v.ogg", vorbisOgg(comments)));
    CHECK(t.title == "Opus Song" && t.number == 2);
    // A comment packet longer than 255 bytes spans several lacing values.
    const QByteArray big = vorbisBlock({"TITLE=Long", "COMMENT=" + QByteArray(700, 'x'), "ALBUM=Big"});
    t = readLocalTrack(write(d, "big.opus", opus(big)));
    CHECK(t.title == "Long" && t.album == "Big");
    t = readLocalTrack(write(d, "junk.ogg", QByteArray(100, 0x42)));
    CHECK(t.title == "junk");
    t = readLocalTrack(write(d, "trunc.opus", opus(comments).left(60)));
    CHECK(t.title == "trunc");
}

void testAlbumOrderAndExtensions(const QDir &d)
{
    const QDir lib(d.filePath("album"));
    write(lib, "a.mp3", id3(3, {frame("TIT2", "Zulu", false, 0), frame("TALB", "LP", false, 0), frame("TRCK", "1", false, 0)}));
    write(lib, "b.m4a", mp4(mp4Text("\xa9" "nam", "Mike") + mp4Text("\xa9" "alb", "LP"), true));
    write(lib, "c.opus", opus(vorbisBlock({"TITLE=Yankee", "ALBUM=LP", "TRACKNUMBER=2"})));
    write(lib, "d.ogg", vorbisOgg(vorbisBlock({"TITLE=Alpha", "ALBUM=LP"})));
    write(lib, "e.aac", QByteArray(200, 0x42));
    write(lib, "f.wav", QByteArray(200, 0x42));
    const LocalScan scan = scanLocalMusic({lib.path()});
    CHECK(scan.tracks.size() == 6);
    AlbumIndex index;
    index.rebuild(scan);
    const QVector<int> rows = index.rows(index.keys().value(0));
    QStringList titles;
    for (int row : rows) titles << scan.tracks.at(row).title;
    CHECK((titles == QStringList{"Zulu", "Yankee", "Alpha", "Mike"}));
    CHECK(index.rows(index.keys().value(1)).size() == 2);
}

void testCompilationAlbumIndex(const QDir &d)
{
    const QString mp3 = write(d, "compilation/1.mp3", id3(3, {frame("TPE1", "First Artist", false, 0),
        frame("TPE2", "Various Artists", false, 0), frame("TALB", "A Mix", false, 0), frame("TRCK", "1", false, 0)}));
    const QString flacPath = write(d, "compilation/2.flac", flac(vorbisBlock({"ARTIST=Second Artist",
        "ALBUMARTIST=VARIOUS ARTISTS", "ALBUM=A  MIX", "TRACKNUMBER=2"})));
    const QString m4a = write(d, "compilation/3.m4a", mp4(mp4Text("aART", "Various Artists") +
        mp4Text("\xa9" "ART", "Third Artist") + mp4Text("\xa9" "alb", "A Mix"), true));
    LocalScan scan;
    scan.tracks = {readLocalTrack(flacPath), readLocalTrack(m4a), readLocalTrack(mp3)};
    CHECK(scan.tracks[0].artist == "Second Artist" && scan.tracks[0].albumArtist == "VARIOUS ARTISTS");
    CHECK(scan.tracks[1].artist == "Third Artist" && scan.tracks[1].albumArtist == "Various Artists");
    CHECK(scan.tracks[2].artist == "First Artist" && scan.tracks[2].albumArtist == "Various Artists");
    LocalTrack sameTitle = scan.tracks[2];
    sameTitle.albumArtist.clear();
    sameTitle.artist = "Another Band";
    sameTitle.path = "/other/1.mp3";
    scan.tracks.append(sameTitle);
    LocalTrack unknown;
    unknown.path = "/one/track.mp3";
    scan.tracks.append(unknown);
    unknown.path = "/two/track.mp3";
    scan.tracks.append(unknown);
    unknown.sourceId = "other-source";
    scan.tracks.append(unknown);

    AlbumIndex index;
    index.rebuild(scan);
    const QString key = index.keyForRow(2);
    CHECK(index.keys().size() == 5);
    CHECK(index.rows(key) == (QVector<int>{2, 0, 1}));
    CHECK(index.keysForArtist("First Artist") == QStringList{key});
    CHECK(index.keysForArtist("Second Artist") == QStringList{key});
    CHECK(index.keysForArtist("Third Artist") == QStringList{key});
    CHECK(index.keyForRow(3) != key);
    CHECK(index.keysForArtist("").size() == 3);
}

void testCaseInsensitiveGrouping()
{
    // Keys: case, whitespace, invisible characters, compatibility forms and typographic punctuation.
    CHECK(Grouping::key("ABBA") == Grouping::key("  abba "));
    CHECK(Grouping::key("Abba") == Grouping::key(QString::fromUtf8("A\xE2\x80\x8B" "bba")));
    CHECK(Grouping::key(QString::fromUtf8("Guns N\xE2\x80\x99 Roses")) == Grouping::key("guns n' roses"));
    CHECK(Grouping::key(QString::fromUtf8("Jay\xE2\x80\x93Z")) == Grouping::key("jay-z"));
    CHECK(Grouping::key(QString::fromUtf8("\xEF\xBC\xA1\xEF\xBC\xA2\xEF\xBC\xA2\xEF\xBC\xA1")) == Grouping::key("abba")); // fullwidth
    CHECK(Grouping::key("Two   Words") == Grouping::key("two words"));
    CHECK(Grouping::key(QString::fromUtf8("Wait\xE2\x80\xA6")) == Grouping::key("wait..."));
    CHECK(Grouping::key("").isEmpty() && Grouping::key("  \t ").isEmpty());
    // There is no "The" handling.
    CHECK(Grouping::key("The Who") != Grouping::key("Who"));
    // Labels: most uppercase wins, then more tracks, then the lexically smallest.
    CHECK(Grouping::chooseLabel({{"abba", 5}, {"ABBA", 1}, {"Abba", 9}}) == "ABBA");
    CHECK(Grouping::chooseLabel({{"Abba", 1}, {"AbbA", 3}}) == "AbbA");
    CHECK(Grouping::chooseLabel({{"Aa", 1}, {"aA", 1}}) == "Aa");
    CHECK(Grouping::tidy(QString::fromUtf8("  Ab\xE2\x80\x8B" "  ba ")) == "Ab ba");

    // The index merges artists and albums by key; one artist row, one album, labels from the tags.
    LocalScan scan;
    const auto track = [&](const char *path, const char *artist, const char *album, const char *title, int number) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.album = album; t.title = title; t.number = number;
        scan.tracks.append(t);
    };
    track("/m/abba/1.mp3", "Abba", "Gold", "One", 1);
    track("/m/abba/2.mp3", "ABBA", "GOLD", "Two", 2);
    track("/m/abba/3.mp3", " abba ", "gold ", "Three", 3);
    track("/m/other/1.mp3", "Other", "Gold", "Four", 1);
    AlbumIndex index;
    index.rebuild(scan);
    const QStringList listed = index.artists().listed();
    CHECK(listed.size() == 2);
    CHECK(index.artists().label(index.artists().performers(0).value(0)) == "ABBA");
    CHECK(index.artists().performers(0) == index.artists().performers(2));
    const QStringList abbaAlbums = index.keysForArtist("abba");
    CHECK(abbaAlbums.size() == 1);
    CHECK(index.rows(abbaAlbums.value(0)) == (QVector<int>{0, 1, 2}));
    CHECK(index.albumLabel(abbaAlbums.value(0)) == "GOLD");
    CHECK(index.keyForRow(3) != index.keyForRow(0)); // the same title by another artist is another album
    CHECK(index.keysForArtist("ABBA") == abbaAlbums && index.keysForArtist(listed.value(0)).size() + index.keysForArtist(listed.value(1)).size() == 2);
    CHECK(index.rowsForArtist("Abba") == (QVector<int>{0, 1, 2}));
    CHECK(index.keysForArtist("Nobody").isEmpty());
    CHECK(index.matches(0, Grouping::key("GOLD")) && index.matches(1, Grouping::key("abba")) && !index.matches(3, Grouping::key("abba")));
    // A different folder with the same artist and title is the same album.
    track("/m/live/1.mp3", "Abba", "Gold", "Five", 1);
    index.rebuild(scan);
    CHECK(index.keysForArtist("abba").size() == 1 && index.rowsForArtist("abba").size() == 4);
    // Known conflicting years keep the folders apart; a folder without a year joins the first one.
    scan.tracks[0].year = 1976;
    scan.tracks[1].year = 1976;
    scan.tracks[2].year = 1976;
    scan.tracks[4].year = 1992; // /m/live/1.mp3
    index.rebuild(scan);
    CHECK(index.keysForArtist("abba").size() == 2);
    scan.tracks[4].year = 0;
    index.rebuild(scan);
    CHECK(index.keysForArtist("abba").size() == 1);
    // Different release ids stay apart.
    scan.tracks[0].releaseMbid = scan.tracks[1].releaseMbid = scan.tracks[2].releaseMbid = "11111111-1111-1111-1111-111111111111";
    scan.tracks[4].releaseMbid = "22222222-2222-2222-2222-222222222222";
    index.rebuild(scan);
    CHECK(index.keysForArtist("abba").size() == 2);
    // A different artist with the same album title is another album; empty album titles never merge across folders.
    CHECK(index.keyForRow(3) != index.keyForRow(0));
    track("/m/n1/1.mp3", "Nobody", "", "Six", 1);
    track("/m/n2/1.mp3", "Nobody", "", "Seven", 1);
    index.rebuild(scan);
    CHECK(index.keyForRow(5) != index.keyForRow(6));
    // Disc subfolders of one release share an album, also next to a same-titled release in a sibling folder.
    track("/m/box/CD 1/1.mp3", "Boxer", "Boxed", "A", 1);
    track("/m/box/CD 2/1.mp3", "Boxer", "Boxed", "B", 1);
    track("/m/box2/1.mp3", "Boxer", "Boxed", "C", 1);
    index.rebuild(scan);
    CHECK(index.keyForRow(7) == index.keyForRow(8) && index.keyForRow(7) == index.keyForRow(9));
    CHECK(index.keysForArtist("Boxer").size() == 1);
}

// Accents do not make names different, for grouping and for search; the label keeps the accented spelling.
void testAccentGrouping()
{
    const auto u = [](const char *text) { return QString::fromUtf8(text); };
    CHECK(Grouping::key(u("Mot\xC3\xB6rhead")) == Grouping::key("Motorhead"));
    CHECK(Grouping::key(u("H\xC3\xA4\xC3\xA4y\xC3\xB6")) == Grouping::key("Haayo"));
    CHECK(Grouping::key(u("Beyonc\xC3\xA9")) == Grouping::key("BEYONCE"));
    CHECK(Grouping::key(u("Cafe\xCC\x81")) == Grouping::key("Caf\xC3\xA9")); // decomposed and composed forms
    CHECK(Grouping::key(u("\xC3\x98rjan")) == Grouping::key("Orjan"));              // Ø
    CHECK(Grouping::key(u("S\xC3\xB8ren \xC3\x86" "ble")) == Grouping::key("Soren Aeble"));
    CHECK(Grouping::key(u("\xC5\x93uvre")) == Grouping::key("oeuvre"));
    CHECK(Grouping::key(u("Stra\xC3\x9F" "e")) == Grouping::key("Strasse"));
    CHECK(Grouping::key(u("\xC5\x81" "\xC3\xB3" "d\xC5\xBA")) == Grouping::key("Lodz"));
    CHECK(Grouping::key(u("\xC4\x90" "or\xC4\x91" "e")) == Grouping::key("Dorde"));
    CHECK(Grouping::key(u("\xC3\x9E" "or")) == Grouping::key("thor"));
    CHECK(Grouping::key(u("\xC4\xB0stanbul")) == Grouping::key("istanbul"));
    // Letters of other scripts keep what makes them different.
    CHECK(Grouping::key(u("\xD0\x99" "\xD0\xBE")) != Grouping::key(u("\xD0\x98" "\xD0\xBE"))); // Й against И
    CHECK(Grouping::key(u("\xE3\x81\x8B")) != Grouping::key(u("\xE3\x81\x8C")));                  // か against が
    CHECK(Grouping::key(u("\xEA\xB0\x80")) == u("\xEA\xB0\x80"));                                // Hangul stays whole
    CHECK(Grouping::key(u("\xE0\xA4\x95\xE0\xA4\xBF")) != Grouping::key(u("\xE0\xA4\x95")));      // Devanagari vowel sign
    CHECK(Grouping::key("Mot\xC3\xB6rhead") != Grouping::key("Motorhed"));

    // The label of the group is the accented spelling.
    CHECK(Grouping::chooseLabel({{u("Mot\xC3\xB6rhead"), 1}, {"Motorhead", 1}}) == u("Mot\xC3\xB6rhead"));
    LocalScan scan;
    const auto track = [&](const char *path, const QString &artist, const QString &album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/m/1.mp3", "Motorhead", "Overkill");
    track("/m/2.mp3", u("Mot\xC3\xB6rhead"), "Overkill");
    track("/m/3.mp3", "motorhead", "OVERKILL");
    track("/h/1.mp3", u("H\xC3\xA4\xC3\xA4y\xC3\xB6"), u("Y\xC3\xB6"));
    track("/h/2.mp3", "Haayo", "Yo");
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.artists().listed().size() == 2);
    const QString motorhead = index.artists().performers(0).value(0);
    CHECK(index.artists().performers(1).value(0) == motorhead && index.artists().performers(2).value(0) == motorhead);
    CHECK(index.artists().label(motorhead) == u("Mot\xC3\xB6rhead"));
    CHECK(index.artists().label(index.artists().performers(3).value(0)) == u("H\xC3\xA4\xC3\xA4y\xC3\xB6"));
    CHECK(index.artists().performers(3) == index.artists().performers(4));
    // The same release folder, accented or not, is one album with the accented title.
    CHECK(index.keyForRow(0) == index.keyForRow(1) && index.keyForRow(1) == index.keyForRow(2));
    CHECK(index.albumLabel(index.keyForRow(0)) == "OVERKILL" || index.albumLabel(index.keyForRow(0)) == "Overkill");
    CHECK(index.keysForArtist("motorhead") == index.keysForArtist(u("Mot\xC3\xB6rhead")));
    CHECK(index.rowsForArtist("MOTORHEAD") == (QVector<int>{0, 1, 2}));
    // Search matches the same way.
    CHECK(index.matches(1, Grouping::key("motorhead")) && index.matches(0, Grouping::key(u("mot\xC3\xB6rhead"))));
    CHECK(index.matches(3, Grouping::key("haayo")) && !index.matches(3, Grouping::key("motorhead")));
}

// " & " and a standalone "and" are the same; nothing else is treated as a conjunction and names are never split.
void testAmpersandAndAnd()
{
    CHECK(Grouping::key("Simon & Garfunkel") == Grouping::key("Simon and Garfunkel"));
    CHECK(Grouping::key("Simon AND Garfunkel") == Grouping::key("simon & garfunkel"));
    CHECK(Grouping::key("Earth, Wind & Fire") == Grouping::key("earth, wind and fire"));
    CHECK(Grouping::key("A and B and C") == Grouping::key("A & B & C"));
    CHECK(Grouping::key("a and and b") == Grouping::key("a & & b"));
    // "and" inside words, at the ends of the text and without spaces on both sides stays.
    CHECK(Grouping::key("Sandy Landy") != Grouping::key("S & y L & y"));
    CHECK(Grouping::key("Band") == "band" && Grouping::key("Brand New") == "brandnew");
    CHECK(Grouping::key("And One") == "andone" && Grouping::key("Dance and") == "danceand");
    CHECK(Grouping::key("And One") != Grouping::key("One") && Grouping::key("Dance and") != Grouping::key("Dance"));
    // Without spaces around it the "&" is punctuation like any other, and is dropped.
    CHECK(Grouping::key("AC&DC") == "acdc" && Grouping::key("Hall &Oates") == Grouping::key("Hall and Oates"));
    // "n'" and "ja" are not conjunctions here.
    CHECK(Grouping::key("Guns n' Roses") != Grouping::key("Guns and Roses"));
    CHECK(Grouping::key("Tom ja Jerry") != Grouping::key("Tom and Jerry"));
    CHECK(Grouping::key("Rock n Roll") != Grouping::key("Rock and Roll"));
    // Names with commas, ampersands and slashes stay whole.
    CHECK(Grouping::key("Earth, Wind & Fire") != Grouping::key("Earth"));

    LocalScan scan;
    const auto track = [&](const char *path, const char *artist, const char *album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/s/1.mp3", "Simon & Garfunkel", "Bookends");
    track("/s/2.mp3", "Simon and Garfunkel", "Bookends");
    track("/e/1.mp3", "Earth, Wind & Fire", "That's the Way");
    track("/e/2.mp3", "Earth", "Other");
    track("/b/1.mp3", "Band", "Sandy");
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.artists().listed().size() == 4);
    CHECK(index.artists().performers(0) == index.artists().performers(1));
    CHECK(index.artists().label(index.artists().performers(0).value(0)) == "Simon & Garfunkel" || index.artists().label(index.artists().performers(0).value(0)) == "Simon and Garfunkel");
    CHECK(index.artists().performers(2).size() == 1 && index.artists().performers(2) != index.artists().performers(3));
    CHECK(index.artists().label(index.artists().performers(2).value(0)) == "Earth, Wind & Fire");
    CHECK(index.keyForRow(0) == index.keyForRow(1));
    CHECK(index.keysForArtist("simon AND garfunkel") == index.keysForArtist("Simon & Garfunkel") && index.keysForArtist("Simon & Garfunkel").size() == 1);
    // Search finds either spelling, and "and" still finds words that contain it.
    CHECK(index.matches(0, Grouping::key("simon and garf")) && index.matches(1, Grouping::key("simon & garf")));
    CHECK(index.matches(0, Grouping::key("simon and")) && index.matches(0, Grouping::key("simon &")) && index.matches(1, Grouping::key("simon and")));
    CHECK(index.matches(2, Grouping::key("wind and fire")) && index.matches(2, Grouping::key("wind & fire")));
    CHECK(index.matches(4, Grouping::key("and")) && index.matches(0, Grouping::key("and")) && !index.matches(3, Grouping::key("and")));
}

// A featured artist is not part of the artist: "X feat. Y" is filed under X, and the track keeps its own credit.
void testFeaturedArtists()
{
    const auto split = [](const char *credit) {
        const Grouping::FeaturedCredit c = Grouping::splitFeatured(credit);
        return c.main + "|" + c.featured;
    };
    CHECK(split("Daft Punk feat. Pharrell Williams") == "Daft Punk|Pharrell Williams");
    CHECK(split("Daft Punk Feat Pharrell") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk ft. Pharrell") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk FT Pharrell") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk featuring Pharrell & Nile") == "Daft Punk|Pharrell & Nile");
    CHECK(split("Daft Punk (feat. Pharrell)") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk (Feat Pharrell)") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk [FT Pharrell]") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk [ft. Pharrell]") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk (featuring Pharrell)") == "Daft Punk|Pharrell");
    CHECK(split("  Daft Punk  feat.  Pharrell  ") == "Daft Punk|Pharrell");
    // Whole words only, and nothing else is split.
    CHECK(split("Little Feat") == "Little Feat|");
    CHECK(split("Little Feat & Friends") == "Little Feat & Friends|");
    CHECK(split("Daft Punk") == "Daft Punk|");
    CHECK(split("Defeat") == "Defeat|");
    CHECK(split("Soft Machine") == "Soft Machine|");
    CHECK(split("Left feather") == "Left feather|");
    CHECK(split("Ft Lauderdale") == "Ft Lauderdale|");
    CHECK(split("feat. Nobody") == "feat. Nobody|");
    CHECK(split("Band ft.") == "Band ft.|");
    CHECK(split("A, B & C / D and E") == "A, B & C / D and E|");
    CHECK(split("") == "|");

    LocalScan scan;
    const auto track = [&](const char *path, const char *artist, const char *albumArtist, const char *album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.albumArtist = albumArtist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/d/1.mp3", "Daft Punk", "", "Discovery");
    track("/d/2.mp3", "Daft Punk feat. Romanthony", "", "Discovery");
    track("/d/3.mp3", "daft punk (ft. Todd Edwards)", "", "Discovery");
    track("/x/1.mp3", "Pharrell", "", "Single");
    track("/x/2.mp3", "Pharrell feat. Somebody", "Daft Punk feat. Pharrell", "Collab");
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.artists().listed().size() == 2);
    CHECK(index.artists().performers(0) == index.artists().performers(1) && index.artists().performers(1) == index.artists().performers(2));
    CHECK(index.artists().label(index.artists().performers(0).value(0)) == "Daft Punk");
    CHECK(index.keyForRow(0) == index.keyForRow(1) && index.keyForRow(1) == index.keyForRow(2));
    CHECK(index.rowsForArtist("Daft Punk") == (QVector<int>{0, 1, 2}));
    CHECK(index.rowsForArtist("Daft Punk feat. Romanthony") == (QVector<int>{0, 1, 2})); // a track's credit leads to the artist
    CHECK(index.keysForArtist("daft punk ft. anyone") == index.keysForArtist("Daft Punk"));
    // Pharrell is a performer of the last track, and the album credit "Daft Punk feat. Pharrell" is Daft Punk's.
    CHECK(index.artists().performers(4) == index.artists().performers(3));
    CHECK(index.artists().label(index.artists().performers(3).value(0)) == "Pharrell");
    CHECK(index.artists().credit(4) == index.artists().performers(0).value(0));
    CHECK(index.rowsForArtist("Pharrell") == (QVector<int>{4, 3})); // album by album: Collab, then Single
    // Search still finds the guest on the track.
    CHECK(index.matches(1, Grouping::key("romanthony")) && !index.matches(0, Grouping::key("romanthony")));
}

// Punctuation and spacing do not make artists or albums different; names of only symbols stay apart.
void testPunctuationAndSpacing()
{
    const auto u = [](const char *text) { return QString::fromUtf8(text); };
    CHECK(Grouping::key("AC/DC") == Grouping::key("ACDC") && Grouping::key("AC-DC") == Grouping::key("AC DC"));
    CHECK(Grouping::key("AC/DC") == Grouping::key("AC-DC") && Grouping::key("ac/dc") == "acdc");
    CHECK(Grouping::key("1200 Mic's") == Grouping::key("1200 Mics") && Grouping::key("1200 Mic's") == "1200mics");
    CHECK(Grouping::key("Guns N' Roses") == Grouping::key("Guns N Roses") && Grouping::key("Guns N' Roses") == Grouping::key(u("Guns N\xE2\x80\x99 Roses")));
    CHECK(Grouping::key("Simon & Garfunkel") == Grouping::key("Simon and Garfunkel"));
    CHECK(Grouping::key("Earth, Wind & Fire") == Grouping::key("earth wind and fire"));
    // Different letters or numbers still differ; there is no "The" handling.
    CHECK(Grouping::key("AC/DC") != Grouping::key("AC/DC 2") && Grouping::key("Blink-182") != Grouping::key("Blink-183"));
    CHECK(Grouping::key("Earth, Wind & Fire") != Grouping::key("Earth"));
    CHECK(Grouping::key("Mot\xC3\xB6rhead") != Grouping::key("Motor head x"));
    // Letters and numbers of any script stay, with the marks that belong to them.
    CHECK(Grouping::key(u("\xD0\x9C\xD0\xB5\xD0\xBB\xD0\xBE\xD0\xB4\xD0\xB8\xD1\x8F")) == u("\xD0\xBC\xD0\xB5\xD0\xBB\xD0\xBE\xD0\xB4\xD0\xB8\xD1\x8F"));
    CHECK(Grouping::key(u("\xE5\xAE\x87\xE5\xA4\xA7 - \xE3\x81\x8B")) == u("\xE5\xAE\x87\xE5\xA4\xA7\xE3\x81\x8B"));
    CHECK(Grouping::key(u("\xE0\xA4\x95\xE0\xA4\xBF")) == u("\xE0\xA4\x95\xE0\xA4\xBF"));  // Devanagari keeps its vowel sign
    CHECK(Grouping::key(u("\xF0\xA0\x80\x80 x")) == u("\xF0\xA0\x80\x80x"));                  // a letter outside the BMP
    // Names without a letter or a number keep their characters, so they do not become one group.
    CHECK(!Grouping::key("!!!").isEmpty() && !Grouping::key(u("\xC3\xB7")).isEmpty());
    CHECK(Grouping::key("!!!") != Grouping::key(u("\xC3\xB7")) && Grouping::key("!!!") != Grouping::key("???"));
    CHECK(Grouping::key("!!!") != Grouping::key("") && Grouping::key("!!!") != Grouping::key("Abba"));
    CHECK(Grouping::key("!!!") == Grouping::key("  !!! "));
    CHECK(Grouping::key("").isEmpty() && Grouping::key(" - ").size() > 0);
    // Search text: stripped, and with "and" for the "&".
    CHECK(Grouping::searchText("AC/DC") == "acdc" && Grouping::searchText("Simon & Garfunkel") == "simongarfunkel\nsimonandgarfunkel");
    // Labels: AC/DC with the most tracks wins over ACDC; with equal tracks the lexically smallest does.
    CHECK(Grouping::chooseLabel({{"AC/DC", 5}, {"ACDC", 1}}) == "AC/DC");
    CHECK(Grouping::chooseLabel({{"AC/DC", 1}, {"ACDC", 1}, {"AC-DC", 1}}) == "AC-DC");
    CHECK(Grouping::chooseLabel({{"AC/DC", 2}, {"ACDC", 1}}) == "AC/DC");
    CHECK(Grouping::chooseLabel({{"Guns N Roses", 1}, {"Guns N' Roses", 1}}) == "Guns N' Roses");
    CHECK(Grouping::chooseLabel({{"ACDC", 1}, {"AC/DC", 1}}) == "AC/DC");

    LocalScan scan;
    const auto track = [&](const char *path, const QString &artist, const QString &albumArtist, const QString &album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.albumArtist = albumArtist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/a/1.mp3", "AC/DC", "", "Back in Black");
    track("/a/2.mp3", "AC/DC", "", "Back in Black");
    track("/a/3.mp3", "AC/DC", "", "Back in Black");
    track("/b/1.mp3", "ACDC", "", "Highway to Hell");
    track("/b/2.mp3", "AC-DC", "AC DC", "Highway To Hell!");
    track("/d/1.mp3", "AC DC", "", "Other");
    track("/m/1.mp3", "1200 Mic's", "", "One");
    track("/m/2.mp3", "1200 Mics", "", "One");
    track("/s/1.mp3", "!!!", "", "Symbols");
    track("/s/2.mp3", u("\xC3\xB7"), "", "Symbols");
    track("/s/3.mp3", "Abba", "", "Symbols");
    track("/e/1.mp3", "Earth, Wind & Fire", "", "EWF");
    track("/e/2.mp3", "Earth", "", "EWF");
    AlbumIndex index;
    index.rebuild(scan);
    const ArtistGroups &artists = index.artists();
    const QString acdc = artists.performers(0).value(0);
    for (int row = 0; row < 6; ++row) CHECK(artists.performers(row) == QStringList{acdc});
    CHECK(artists.label(acdc) == "AC/DC");
    CHECK(artists.performers(6) == artists.performers(7) && artists.performers(6) != artists.performers(0));
    CHECK(artists.label(artists.performers(6).value(0)).startsWith("1200 Mic"));
    const QString bang = artists.performers(8).value(0), divide = artists.performers(9).value(0);
    CHECK(bang != divide && bang != acdc && divide != acdc && bang != artists.performers(10).value(0));
    CHECK(artists.label(bang) == "!!!" && artists.label(divide) == u("\xC3\xB7"));
    CHECK(artists.performers(11) != artists.performers(12));
    CHECK(artists.listed().size() == 7); // AC/DC, 1200 Mics, !!!, ÷, Abba, Earth Wind & Fire, Earth
    // Albums: the same title apart from punctuation and case is one album; others stay apart.
    CHECK(index.keyForRow(3) == index.keyForRow(4) && index.keyForRow(3) != index.keyForRow(0) && index.keyForRow(5) != index.keyForRow(4));
    // Every way to the artist reaches all variants: names, ids, whole-artist playlist add and multi-select.
    const QVector<int> all{0, 1, 2, 3, 4, 5};
    QVector<int> sorted = index.rowsForArtist("ac dc");
    std::sort(sorted.begin(), sorted.end());
    CHECK(sorted == all);
    QVector<int> byId = index.rowsForArtist(acdc), byName = index.rowsForArtist("AC-DC"), byCredit = index.rowsForArtist("ACDC");
    std::sort(byId.begin(), byId.end()); std::sort(byName.begin(), byName.end()); std::sort(byCredit.begin(), byCredit.end());
    CHECK(byId == all && byName == all && byCredit == all);
    CHECK(index.keysForArtist("acdc") == index.keysForArtist(acdc) && index.keysForArtist(acdc).size() == 3);
    // Search finds them with or without the punctuation and spaces.
    for (const char *needle : {"acdc", "ac dc", "AC/DC", "ac-dc", "a c d c"})
        for (int row = 0; row < 6; ++row) CHECK(index.matches(row, Grouping::key(needle)));
    CHECK(!index.matches(6, Grouping::key("acdc")) && index.matches(6, Grouping::key("1200 mics")) && index.matches(7, Grouping::key("1200 mic's")));
    CHECK(index.matches(8, Grouping::key("!!!")) && !index.matches(9, Grouping::key("!!!")));
    // Multi-select and whole-artist add: the Library collects the rows of each picked artist.
    CHECK(index.artists().resolve("AC DC") == acdc && index.artists().resolve("1200 Mics") == artists.performers(6).value(0));
}

// "Artist - Topic" (YouTube Music) is the artist.
void testTopicSuffix()
{
    const auto u = [](const char *text) { return QString::fromUtf8(text); };
    CHECK(Grouping::withoutTopicSuffix("Aaliyah - Topic") == "Aaliyah");
    CHECK(Grouping::withoutTopicSuffix("Aaliyah - TOPIC") == "Aaliyah" && Grouping::withoutTopicSuffix("Aaliyah  -  topic ") == "Aaliyah");
    CHECK(Grouping::withoutTopicSuffix(u("Aaliyah \xE2\x80\x93 Topic")) == "Aaliyah" && Grouping::withoutTopicSuffix(u("Aaliyah \xE2\x80\x94 Topic")) == "Aaliyah");
    CHECK(Grouping::withoutTopicSuffix("Earth, Wind & Fire - Topic") == "Earth, Wind & Fire");
    CHECK(Grouping::withoutTopicSuffix("Topic") == "Topic" && Grouping::withoutTopicSuffix("- Topic") == "- Topic");
    CHECK(Grouping::withoutTopicSuffix("Aaliyah-Topic") == "Aaliyah-Topic" && Grouping::withoutTopicSuffix("Aaliyah Topic") == "Aaliyah Topic");
    CHECK(Grouping::withoutTopicSuffix("Aaliyah - Topics") == "Aaliyah - Topics" && Grouping::withoutTopicSuffix("Topic - Aaliyah") == "Topic - Aaliyah");
    CHECK(Grouping::withoutTopicSuffix("Aaliyah") == "Aaliyah" && Grouping::withoutTopicSuffix("").isEmpty());

    LocalScan scan;
    const auto track = [&](const char *path, const char *artist, const char *albumArtist, const char *album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.albumArtist = albumArtist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/a/1.mp3", "Aaliyah - Topic", "", "One in a Million");
    track("/a/2.mp3", "Aaliyah", "", "One in a Million");
    track("/a/3.mp3", "Aaliyah", "Aaliyah - Topic", "Age Ain't Nothing");
    track("/t/1.mp3", "Topic", "", "Single");
    track("/t/2.mp3", "Topic - Topic", "", "Single");
    AlbumIndex index;
    index.rebuild(scan);
    const ArtistGroups &artists = index.artists();
    CHECK(artists.performers(0) == artists.performers(1) && artists.performers(1) == artists.performers(2));
    CHECK(artists.label(artists.performers(0).value(0)) == "Aaliyah");
    CHECK(artists.credit(2) == artists.performers(0).value(0));
    CHECK(artists.performers(3) == artists.performers(4) && artists.performers(3) != artists.performers(0));
    CHECK(artists.label(artists.performers(3).value(0)) == "Topic");
    CHECK(artists.listed().size() == 2);
    CHECK(artists.resolve("Aaliyah - Topic") == artists.performers(0).value(0) && artists.resolve("aaliyah") == artists.performers(0).value(0));
    CHECK(index.rowsForArtist("Aaliyah - Topic").size() == 3 && index.keysForArtist("Aaliyah - Topic") == index.keysForArtist("Aaliyah"));
    CHECK(index.matches(0, Grouping::key("aaliyah")));
}

// "X Feat Y" without a dot splits, except for band names and credits the library has whole.
void testBareFeat()
{
    struct Split {
        static QString of(const char *credit, const QSet<QString> &whole)
        {
            const Grouping::FeaturedCredit c = Grouping::splitFeatured(credit, whole);
            return c.main + "|" + c.featured;
        }
    };
    const auto split = [](const char *credit) { return Split::of(credit, QSet<QString>()); };
    const auto splitWith = [](const char *credit, const QSet<QString> &whole) { return Split::of(credit, whole); };
    CHECK(split("5Lan Feat Handy") == "5Lan|Handy" && split("5Lan feat Handy") == "5Lan|Handy" && split("5Lan FEAT Handy") == "5Lan|Handy");
    CHECK(split("5Lan Ft Handy") == "5Lan|Handy" && split("5Lan ft Handy & Co") == "5Lan|Handy & Co");
    CHECK(split("  5Lan   Feat   Handy ") == "5Lan|Handy");
    CHECK(split("A Feat B feat. C") == "A|B feat. C" && split("A feat. B Feat C") == "A|B Feat C");
    // Never split: nothing after the word, no main artist, part of a word.
    CHECK(split("Artist Feat") == "Artist Feat|" && split("Artist Ft") == "Artist Ft|" && split("Artist feat ") == "Artist feat |");
    CHECK(split("Feat Handy") == "Feat Handy|" && split("Ft Lauderdale") == "Ft Lauderdale|");
    CHECK(split("Defeat Handy") == "Defeat Handy|" && split("Artist Featured Handy") == "Artist Featured Handy|");
    // Band names that contain the word.
    CHECK(split("Little Feat") == "Little Feat|" && split("Little Feat & Friends") == "Little Feat & Friends|");
    CHECK(split("little feat and friends") == "little feat and friends|");
    CHECK(split("Little Feat feat. Somebody") == "Little Feat|Somebody");
    CHECK(split("Little Feat Feat Somebody") == "Little Feat|Somebody");
    // The data rule: a credit "X Feat" in the library keeps "X Feat Y" whole.
    CHECK(Grouping::bareFeatName("Artist Feat") == Grouping::key("artist feat") && Grouping::bareFeatName("Artist ft ") == Grouping::key("Artist Ft"));
    CHECK(Grouping::bareFeatName("Feat").isEmpty() && Grouping::bareFeatName("Artist Feat Y").isEmpty() && Grouping::bareFeatName("Artist feat.").isEmpty());
    CHECK(splitWith("Artist Feat Y", {Grouping::bareFeatName("Artist Feat")}) == "Artist Feat Y|");
    CHECK(splitWith("Other Feat Y", {Grouping::bareFeatName("Artist Feat")}) == "Other|Y");
    // The dotted forms and "featuring" behave as before.
    CHECK(split("Daft Punk feat. Pharrell") == "Daft Punk|Pharrell" && split("Daft Punk featuring Pharrell") == "Daft Punk|Pharrell");
    CHECK(split("Daft Punk (Feat Pharrell)") == "Daft Punk|Pharrell" && split("Band ft.") == "Band ft.|");

    LocalScan scan;
    const auto track = [&](const char *path, const char *artist, const char *albumArtist, const char *album) {
        LocalTrack t;
        t.path = path; t.artist = artist; t.albumArtist = albumArtist; t.album = album; t.title = path;
        scan.tracks.append(t);
    };
    track("/l/1.mp3", "5Lan", "", "Solo");
    track("/l/2.mp3", "5Lan Feat Handy", "", "Solo");
    track("/l/3.mp3", "Handy", "", "Handy");
    track("/f/1.mp3", "Little Feat", "", "Dixie Chicken");
    track("/f/2.mp3", "Little Feat & Friends", "", "Live");
    track("/x/1.mp3", "Artist Feat", "", "A");
    track("/x/2.mp3", "Artist Feat Y", "", "A");
    track("/x/3.mp3", "Artist", "Artist Feat Z", "B");
    track("/y/1.mp3", "Solo Ft Guest", "Solo Ft Guest", "C");
    track("/y/2.mp3", "Solo", "", "C");
    AlbumIndex index;
    index.rebuild(scan);
    const ArtistGroups &artists = index.artists();
    CHECK(artists.performers(0) == artists.performers(1) && artists.label(artists.performers(0).value(0)) == "5Lan");
    CHECK(artists.performers(2) != artists.performers(0));
    CHECK(index.matches(1, Grouping::key("handy")) && !index.matches(0, Grouping::key("handy")));
    CHECK(artists.performers(3) != artists.performers(4) && artists.label(artists.performers(4).value(0)) == "Little Feat & Friends");
    // "Artist Feat" exists in the library: "Artist Feat Y" and "Artist Feat Z" stay whole, and "Artist" is a separate artist.
    CHECK(artists.performers(5) != artists.performers(6) && artists.label(artists.performers(6).value(0)) == "Artist Feat Y");
    CHECK(artists.credit(7) != artists.performers(7).value(0) && artists.label(artists.credit(7)) == "Artist Feat Z");
    CHECK(artists.performers(8) == artists.performers(9) && artists.label(artists.performers(8).value(0)) == "Solo");
    CHECK(artists.credit(8) == artists.performers(9).value(0));
    CHECK(artists.resolve("5Lan Feat Somebody") == artists.performers(0).value(0));
    CHECK(artists.resolve("Artist Feat Y") == artists.performers(6).value(0));
    CHECK(index.rowsForArtist("Little Feat & Friends") == (QVector<int>{4}));
    CHECK(artists.listed().size() == 8); // 5Lan, Handy, Little Feat, Little Feat & Friends, Artist Feat, Artist Feat Y, Artist, Solo
}

// MusicBrainz ids: read from ID3 TXXX frames, Vorbis comments and freeform MP4 items; they decide the artist and the album.
const char *const idA = "11111111-2222-3333-4444-555555555555";
const char *const idB = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char *const idC = "01234567-89ab-cdef-0123-456789abcdef";
const char *const release = "99999999-8888-7777-6666-555555555555";

QByteArray txxx(const QByteArray &description, const QByteArray &value, bool v24)
{
    return frame("TXXX", description + QByteArray(1, 0) + value, v24, v24 ? 3 : 0);
}

QByteArray mp4Free(const QByteArray &name, const QList<QByteArray> &values)
{
    QByteArray boxes = mp4Box("mean", be32(0) + "com.apple.iTunes") + mp4Box("name", be32(0) + name);
    for (const QByteArray &v : values) boxes += mp4Box("data", be32(1) + be32(0) + v);
    return mp4Box("----", boxes);
}

void testMusicBrainzIds(const QDir &d)
{
    CHECK(Grouping::musicBrainzIds(QString("%1/%2;%1 junk").arg(idA, idB)) == (QStringList{idA, idB}));
    CHECK(Grouping::musicBrainzIds(QString("  AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE ")) == QStringList{idB});
    CHECK(Grouping::musicBrainzIds("not-an-id 1234 11111111-2222-3333-4444-55555555555").isEmpty());
    CHECK(Grouping::musicBrainzIds(QString("fa%1").arg(idA)).isEmpty() && Grouping::musicBrainzIds("").isEmpty());

    // ID3v2.3 (Latin-1 frames) and v2.4 with UTF-8 and several values.
    LocalTrack t = readLocalTrack(write(d, "mb3.mp3", id3(3, {frame("TPE1", "Band", false, 0),
        txxx("MusicBrainz Album Artist Id", idB, false), txxx("MusicBrainz Album Id", release, false), frame("TXXX", "", false, 0)})));
    CHECK(t.artist == "Band" && t.albumArtistMbids == QStringList{idB} && t.releaseMbid == release && t.artistMbids.isEmpty());
    t = readLocalTrack(write(d, "mb4.mp3", id3(4, {frame("TPE1", "Band", true),
        txxx("MusicBrainz Artist Id", QByteArray(idA) + QByteArray(1, 0) + idB, true), txxx("musicbrainz artist id", idA, true),
        txxx("MusicBrainz Album Id", "garbage", true), txxx("Other", idC, true)})));
    CHECK(t.artistMbids == (QStringList{idA, idB}) && t.albumArtistMbids.isEmpty() && t.releaseMbid.isEmpty());
    // UTF-16 description and value, as written by some taggers.
    QByteArray wide("\xff\xfe");
    for (QChar c : QString("MusicBrainz Artist Id")) { wide += char(c.unicode()); wide += char(0); }
    wide += QByteArray(2, 0) + QByteArray("\xff\xfe");
    for (QChar c : QString(idA)) { wide += char(c.unicode()); wide += char(0); }
    t = readLocalTrack(write(d, "mb16.mp3", id3(4, {frame("TXXX", wide, true, 1)})));
    CHECK(t.artistMbids == QStringList{idA});

    // Vorbis comments: repeated keys, any case.
    t = readLocalTrack(write(d, "mb.flac", flac(vorbisBlock({"ARTIST=Band", QByteArray("MUSICBRAINZ_ARTISTID=") + idA,
        QByteArray("musicbrainz_artistid=") + idB, QByteArray("MUSICBRAINZ_ALBUMARTISTID=") + idC,
        QByteArray("MUSICBRAINZ_ALBUMID=") + release, "MUSICBRAINZ_TRACKID=" + QByteArray(idA)}))));
    CHECK(t.artistMbids == (QStringList{idA, idB}) && t.albumArtistMbids == QStringList{idC} && t.releaseMbid == release);
    t = readLocalTrack(write(d, "mb.opus", opus(vorbisBlock({"TITLE=Opus", QByteArray("MUSICBRAINZ_ARTISTID=") + idA}))));
    CHECK(t.artistMbids == QStringList{idA} && t.releaseMbid.isEmpty());

    // MP4 freeform items.
    t = readLocalTrack(write(d, "mb.m4a", mp4(mp4Text("\xa9" "ART", "Band") + mp4Free("MusicBrainz Artist Id", {idA})
        + mp4Free("MusicBrainz Album Artist Id", {idB}) + mp4Free("MusicBrainz Album Id", {release})
        + mp4Free("MusicBrainz Track Id", {idC}), true)));
    CHECK(t.artist == "Band" && t.artistMbids == QStringList{idA} && t.albumArtistMbids == QStringList{idB} && t.releaseMbid == release);
    t = readLocalTrack(write(d, "mb2.m4a", mp4(mp4Free("MusicBrainz Artist Id", {idA, idB}) + mp4Text("\xa9" "nam", "After"), false)));
    CHECK(t.artistMbids == (QStringList{idA, idB}) && t.title == "After");
    // A freeform item of another application is ignored.
    QByteArray other = mp4Box("----", mp4Box("mean", be32(0) + "com.example") + mp4Box("name", be32(0) + "MusicBrainz Artist Id") + mp4Box("data", be32(1) + be32(0) + idA));
    t = readLocalTrack(write(d, "mb3.m4a", mp4(other, true)));
    CHECK(t.artistMbids.isEmpty());
}

LocalTrack idTrack(const char *path, const char *artist, const char *album, const char *artistId = nullptr,
                   const char *releaseId = nullptr, const char *albumArtist = "", const char *albumArtistId = nullptr)
{
    LocalTrack t;
    t.path = path; t.artist = artist; t.album = album; t.title = path; t.albumArtist = albumArtist;
    if (artistId) t.artistMbids = QStringList{artistId};
    if (albumArtistId) t.albumArtistMbids = QStringList{albumArtistId};
    if (releaseId) t.releaseMbid = releaseId;
    return t;
}

void testMusicBrainzGrouping()
{
    // Names spelled differently but with one id are one artist; the label is the most common spelling's best form.
    LocalScan scan;
    scan.tracks = {idTrack("/m/1.mp3", "The Beatles", "Help!", idA), idTrack("/m/2.mp3", "Beatles, The", "Help!", idA),
                   idTrack("/m/3.mp3", "BEATLES", "Other", idA),
                   // Two different artists with the same name stay apart, and so do their albums.
                   idTrack("/n/1.mp3", "Nirvana", "Songs", idB), idTrack("/n/2.mp3", "Nirvana", "Songs", idC)};
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.artists().performers(0) == index.artists().performers(1) && index.artists().performers(1) == index.artists().performers(2));
    CHECK(index.artists().performers(3) != index.artists().performers(4));
    CHECK(index.artists().listed().size() == 3);
    CHECK(index.keyForRow(3) != index.keyForRow(4));
    CHECK(index.keysForArtist(index.artists().performers(0).value(0)).size() == 2);
    CHECK(index.rowsForArtist(index.artists().performers(3).value(0)) == QVector<int>{3});
    // A name that two ids share is ambiguous: the untagged track is neither of them.
    scan.tracks.append(idTrack("/n/3.mp3", "Nirvana", "Songs"));
    // A name with exactly one id takes untagged tracks of that name in.
    scan.tracks.append(idTrack("/m/4.mp3", "beatles", "Help!"));
    index.rebuild(scan);
    CHECK(index.artists().performers(5) != index.artists().performers(3) && index.artists().performers(5) != index.artists().performers(4));
    CHECK(index.artists().performers(6) == index.artists().performers(0));
    CHECK(index.artists().listed().size() == 4);
    CHECK(!index.artists().resolve("The Beatles").isEmpty() && index.artists().resolve("BEATLES") == index.artists().performers(0).value(0));
    CHECK(index.rowsForArtist("The Beatles") == index.rowsForArtist(index.artists().performers(0).value(0)));

    // The release id decides the album, across folders, spellings and credits.
    scan.tracks.clear();
    scan.tracks = {idTrack("/a/1.mp3", "One", "Mix", nullptr, release), idTrack("/b/2.mp3", "Two", "MIX (Deluxe)", nullptr, release),
                   idTrack("/c/3.mp3", "Three", "Mix", nullptr, nullptr), idTrack("/c/4.mp3", "Four", "Mix", nullptr, idC)};
    scan.tracks[3].sourceId = "";
    index.rebuild(scan);
    CHECK(index.keyForRow(0) == index.keyForRow(1) && index.keyForRow(0) != index.keyForRow(2) && index.keyForRow(3) != index.keyForRow(0));
    CHECK(index.rows(index.keyForRow(0)).size() == 2);
    scan.tracks[1].sourceId = "server";
    index.rebuild(scan);
    CHECK(index.keyForRow(0) != index.keyForRow(1)); // another source is another album

    // Artists with several ids are not one artist, and a featured credit may carry two.
    scan.tracks.clear();
    LocalTrack duo = idTrack("/d/1.mp3", "Simon & Garfunkel", "Bookends");
    duo.artistMbids = QStringList{idA, idB};
    LocalTrack duo2 = duo; duo2.path = "/d/2.mp3"; duo2.artist = "Simon and Garfunkel";
    LocalTrack solo = idTrack("/s/1.mp3", "Simon", "Songs", idA);
    LocalTrack guest = idTrack("/s/2.mp3", "Simon feat. Paul", "Songs");
    guest.artistMbids = QStringList{idA, idC};
    scan.tracks = {duo, duo2, solo, guest};
    index.rebuild(scan);
    CHECK(index.artists().performers(0) == index.artists().performers(1) && index.artists().performers(0) != index.artists().performers(2));
    CHECK(index.artists().label(index.artists().performers(0).value(0)).contains("Garfunkel"));
    CHECK(index.artists().performers(3) == index.artists().performers(2));
    // The album artist id gives the album credit.
    scan.tracks = {idTrack("/v/1.mp3", "A", "Hits", idA, nullptr, "Various Artists", idB), idTrack("/v/2.mp3", "B", "Hits", idB, nullptr, "VA", idB),
                   idTrack("/w/1.mp3", "C", "Hits", idC, nullptr, "Various Artists", idC)};
    index.rebuild(scan);
    CHECK(index.artists().credit(0) == index.artists().credit(1) && index.artists().credit(0) != index.artists().credit(2));
    CHECK(index.artists().credit(0) == index.artists().performers(1).value(0)); // the performer with that id
    CHECK(index.keyForRow(0) == index.keyForRow(1) && index.keyForRow(0) != index.keyForRow(2));
}

// Several values in one tag are several artists; a single name is never split, whatever it contains.
void testMultiValueArtists(const QDir &d)
{
    const QByteArray nul(1, 0);
    // ID3v2.4: NUL-separated values (UTF-8 and UTF-16), also for the album artist.
    LocalTrack t = readLocalTrack(write(d, "mv4.mp3", id3(4, {frame("TPE1", "Alice" + nul + "Bob" + nul + "Alice", true),
        frame("TPE2", QByteArray("Alice") + nul + "Carol", true), frame("TALB", "Duets", true)})));
    CHECK(t.artistValues == (QStringList{"Alice", "Bob"}) && t.artist == "Alice, Bob");
    CHECK(t.albumArtistValues == (QStringList{"Alice", "Carol"}) && t.albumArtist == "Alice, Carol");
    QByteArray wide("\xff\xfe");
    for (QChar c : QString::fromUtf8("Zo\xc3\xa9")) { wide += char(c.unicode()); wide += char(0); }
    wide += QByteArray(2, 0) + QByteArray("\xff\xfe");
    for (QChar c : QString("Yan")) { wide += char(c.unicode()); wide += char(0); }
    t = readLocalTrack(write(d, "mv16.mp3", id3(4, {frame("TPE1", wide, true, 1)})));
    CHECK(t.artistValues == (QStringList{QString::fromUtf8("Zo\xc3\xa9"), "Yan"}));
    // A trailing terminator and a single value are one name; ID3v2.3 and names with separators are never split.
    t = readLocalTrack(write(d, "mv1.mp3", id3(4, {frame("TPE1", "Solo" + nul, true)})));
    CHECK(t.artist == "Solo" && t.artistValues.isEmpty());
    t = readLocalTrack(write(d, "mv3.mp3", id3(3, {frame("TPE1", "Alice/Bob", false, 0), frame("TPE2", "AC/DC", false, 0)})));
    CHECK(t.artist == "Alice/Bob" && t.artistValues.isEmpty() && t.albumArtist == "AC/DC" && t.albumArtistValues.isEmpty());
    t = readLocalTrack(write(d, "mvname.mp3", id3(4, {frame("TPE1", "Simon & Garfunkel; Friends, The / AC/DC feat. Y", true)})));
    CHECK(t.artistValues.isEmpty() && t.artist == "Simon & Garfunkel; Friends, The / AC/DC feat. Y");
    // Repeated Vorbis comments.
    t = readLocalTrack(write(d, "mv.flac", flac(vorbisBlock({"ARTIST=Alice", "artist=Bob", "ARTIST=alice", "ALBUMARTIST=Alice", "ALBUMARTIST=Carol",
                                                              "ALBUM ARTIST=Dave", "ALBUM=Duets"}))));
    CHECK(t.artistValues == (QStringList{"Alice", "Bob", "alice"}) && t.artist == "Alice, Bob, alice"); // names are not merged here
    CHECK(t.albumArtistValues == (QStringList{"Alice", "Carol"}));
    t = readLocalTrack(write(d, "mv.opus", opus(vorbisBlock({"ARTIST=One", "ARTIST=Two"}))));
    CHECK(t.artistValues == (QStringList{"One", "Two"}) && t.artist == "One, Two");
    t = readLocalTrack(write(d, "mv1.opus", opus(vorbisBlock({"ARTIST=Only; Name", "ALBUMARTIST=Only; Name"}))));
    CHECK(t.artist == "Only; Name" && t.artistValues.isEmpty() && t.albumArtistValues.isEmpty());
    // Without an artist the album artist's values stand in for it.
    t = readLocalTrack(write(d, "mva.opus", opus(vorbisBlock({"ALBUMARTIST=Left", "ALBUMARTIST=Right"}))));
    CHECK(t.artist == "Left, Right" && t.artistValues == (QStringList{"Left", "Right"}));

    // The track is listed under every artist; the album belongs to the album artist's first name (or the first artist).
    LocalScan scan;
    const auto track = [&](const char *path, const QStringList &artists, const QStringList &albumArtists, const char *album) {
        LocalTrack x;
        x.path = path; x.title = path; x.album = album;
        x.artist = artists.join(", "); if (artists.size() > 1) x.artistValues = artists;
        x.albumArtist = albumArtists.join(", "); if (albumArtists.size() > 1) x.albumArtistValues = albumArtists;
        scan.tracks.append(x);
    };
    track("/a/1.mp3", {"Alice", "Bob"}, {}, "Duets");
    track("/a/2.mp3", {"ALICE"}, {}, "Duets");
    track("/a/3.mp3", {"Bob", "Zed"}, {}, "Other");
    track("/a/4.mp3", {"Bob", "bob"}, {"Carol", "Dave"}, "Group");
    AlbumIndex index;
    index.rebuild(scan);
    CHECK(index.artists().performers(0).size() == 2 && index.artists().performers(1).size() == 1);
    CHECK(index.artists().performers(0).contains(index.artists().performers(1).value(0)));
    CHECK(index.artists().performers(3).size() == 1); // the same name twice is one performer
    CHECK(index.artists().listed().size() == 3); // Alice, Bob, Zed (Carol and Dave are only album credits)
    CHECK(index.rowsForArtist("Alice") == (QVector<int>{0, 1}));
    CHECK(index.rowsForArtist("bob").size() == 3 && index.rowsForArtist("Zed") == QVector<int>{2});
    CHECK(index.keyForRow(0) == index.keyForRow(1));  // album credit: the first artist
    CHECK(index.artists().credit(0) == index.artists().performers(1).value(0));
    CHECK(index.artists().credit(2) == index.artists().performers(2).value(0) && index.artists().label(index.artists().credit(2)) == "Bob");
    CHECK(index.artists().label(index.artists().credit(3)) == "Carol");
    CHECK(index.keysForArtist("Alice").size() == 1 && index.keysForArtist("Bob").size() == 3);
    CHECK(index.matches(0, Grouping::key("bob")) && index.matches(0, Grouping::key("alice, bob")));
}

void testDuplicateWinners()
{
    LocalTrack a;
    a.path = "/a.mp3"; a.artist = "THE Artist (feat. Guest)"; a.title = "A-Song!";
    a.durationSeconds = 120; a.bitrate = 128000; a.sampleRate = 48000;
    LocalTrack b = a;
    b.path = "/b.flac"; b.artist = "The  Artist"; b.title = "a song feat. Somebody"; b.album = "Other album";
    b.durationSeconds = 123; b.lossless = true; b.bitrate = 200000; b.sampleRate = 44100; b.sourceId = "remote";
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    CHECK(duplicateWinners({b, a}) == (QVector<int>{1, 1}));
    b.sourceId.clear();
    CHECK(duplicateWinners({a, b}) == (QVector<int>{1, 1}));
    b.durationSeconds = 124;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.durationSeconds = 0;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.durationSeconds = 120; b.lossless = false; b.bitrate = 64000;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    b.bitrate = a.bitrate; b.sampleRate = 96000;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{1, 1}));
    b.sampleRate = a.sampleRate;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    b.artist = "Different artist";
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));

    // The same album title in two release folders: the copies are duplicates unless the releases differ.
    b.artist = a.artist; b.title = a.title; b.album = a.album = "Same Album"; b.bitrate = 64000;
    a.path = "/one/a.mp3"; b.path = "/two/b.mp3";
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    a.year = 1999; b.year = 0;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    b.year = 2005;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.year = 1999; b.albumArtist = "Someone Else";
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.albumArtist.clear();
    a.releaseMbid = "11111111-1111-1111-1111-111111111111"; b.releaseMbid = "22222222-2222-2222-2222-222222222222";
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.releaseMbid.clear();
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));

    // Unknown lengths on both: file sizes within 5 % match; further apart, or an unknown size, do not.
    a.releaseMbid.clear(); a.durationSeconds = b.durationSeconds = 0; a.size = 4352000; b.size = 4432246;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 0}));
    b.size = 4352000 * 11 / 10;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.size = 0;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
    b.size = 4432246; b.durationSeconds = 120;
    CHECK(duplicateWinners({a, b}) == (QVector<int>{0, 1}));
}

LocalTrack sourceTrack(const QString &source, const QString &path, const QString &title = "Song")
{
    LocalTrack t;
    t.sourceId = source; t.path = path; t.title = title; t.artist = "Artist"; t.durationSeconds = 200;
    t.bitrate = 128000; t.sampleRate = 44100;
    return t;
}

void testEnabledTracks()
{
    const LocalTrack local = sourceTrack("", "/home/u/Music/a/one.mp3", "One");
    const LocalTrack localOther = sourceTrack("", "/home/u/Music/ab/two.mp3", "Two");
    const LocalTrack serverA = sourceTrack("A", "/m/three.mp3", "Three");
    const LocalTrack serverB = sourceTrack("B", "/m/four.mp3", "Four");
    const QVector<LocalTrack> all{local, localOther, serverA, serverB};

    CHECK(enabledTracks(all, {}, {}).size() == 4);
    // A disabled folder matches by whole path component: /a does not hide /ab.
    QVector<LocalTrack> shown = enabledTracks(all, {"/home/u/Music/a"}, {});
    CHECK(shown.size() == 3 && shown.at(0).title == "Two");
    shown = enabledTracks(all, {}, {"A"});
    CHECK(shown.size() == 3 && shown.at(2).title == "Four");
    shown = enabledTracks(all, {"/home/u/Music/a", "/home/u/Music/ab"}, {"A", "B"});
    CHECK(shown.isEmpty());
    // An unknown or empty source id never hides local tracks.
    CHECK(enabledTracks(all, {}, {"/home"}).size() == 4);

    // Duplicate selection only sees enabled sources: the same song on two servers shows the enabled copy.
    LocalTrack copyA = sourceTrack("A", "/m/song.mp3");
    copyA.lossless = true; copyA.bitrate = 900000; // would win against B's copy
    const LocalTrack copyB = sourceTrack("B", "/m/song.mp3");
    const QVector<LocalTrack> both{copyA, copyB};
    CHECK(duplicateWinners(enabledTracks(both, {}, {})) == (QVector<int>{0, 0}));
    const QVector<LocalTrack> onlyB = enabledTracks(both, {}, {"A"});
    CHECK(onlyB.size() == 1 && onlyB.at(0).sourceId == "B");
    CHECK(duplicateWinners(onlyB) == (QVector<int>{0}));
}

// Queue and playlist entries of a source that is off are unavailable and get skipped like missing tracks.
void testQueueSkipsDisabledSources()
{
    const QVector<LocalTrack> library{sourceTrack("", "/m/one.mp3", "One"), sourceTrack("B", "/m/two.mp3", "Two"),
                                      sourceTrack("", "/m/three.mp3", "Three")};
    const QVector<LocalTrack> shown = enabledTracks(library, {}, {"B"});
    QVector<bool> available;
    for (const LocalTrack &queued : library) {
        bool found = false;
        for (const LocalTrack &t : shown) found = found || (t.sourceId == queued.sourceId && t.path == queued.path);
        available.append(found);
    }
    CHECK((available == QVector<bool>{true, false, true}));
    CHECK(advanceIndex(available, 0, 1, 0, true) == 2);
    CHECK(advanceIndex(available, 2, -1, 0, true) == 0);
    CHECK(advanceIndex(available, 2, 1, 0, false) == -1);
    CHECK(advanceIndex(available, 2, 1, 1, false) == 0);
    // The playing track of a source that was just switched off ends; repeat one then moves on instead of repeating it.
    CHECK(advanceIndex(available, 1, 1, 2, false) == 2);
    CHECK(advanceIndex({false, false}, 0, 1, 1, true) == -1);
}

int scanReport(const QString &dir)
{
    QTextStream out(stdout);
    const LocalScan scan = scanLocalMusic({dir});
    out << "unavailable folders: " << scan.unavailableFolders << "\ntracks: " << scan.tracks.size() << "\n";
    for (const LocalTrack &t : scan.tracks)
        out << "  [" << (t.artist.isEmpty() ? "Unknown artist" : t.artist) << "] ["
            << (t.album.isEmpty() ? "Unknown album" : t.album) << "] " << t.title << "\n";
    return 0;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() == 3 && args.at(1) == "scan") return scanReport(args.at(2));
    if (args.size() == 5 && args.at(1) == "inspect-m4a") {
        QFile file(args.at(2));
        if (!file.open(QIODevice::ReadOnly)) return 2;
        const LocalTrack track = readTrackFromDevice(file, file.fileName());
        CHECK(hasMp4Initialization(file) && track.title == args.at(3) && track.artist == args.at(4));
        CHECK(embeddedPicture(file, file.fileName()).startsWith(QByteArray::fromHex("ffd8")));
        return failures ? 1 : 0;
    }
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
    const QDir d(dir.path());
    testId3v23Latin1AndUtf16(d);
    testId3v24Utf8(d);
    testId3v1Fallback(d);
    testTitleOnlyAndGarbage(d);
    testFlac(d);
    testGstreamerFlac(d);
    testMusicBrainzIds(d);
    testGrouping(d);
    testTrackNumbers(d);
    testMp4(d);
    testIndexedMp4Duration(d);
    testMalformedMedia(d);
    testOgg(d);
    testAlbumOrderAndExtensions(d);
    testCompilationAlbumIndex(d);
    testCaseInsensitiveGrouping();
    testAccentGrouping();
    testAmpersandAndAnd();
    testFeaturedArtists();
    testPunctuationAndSpacing();
    testTopicSuffix();
    testBareFeat();
    testMusicBrainzGrouping();
    testMultiValueArtists(d);
    testDuplicateWinners();
    testEnabledTracks();
    testQueueSkipsDisabledSources();
    std::puts(failures ? "FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
