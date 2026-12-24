// Plain Qt test: playlist storage (create/rename/delete/reorder/missing tracks, schema migration), queue persistence
// and restore logic, and M3U8 export escaping.

#include "m3u.h"
#include "localmusic.h"
#include "playlists.h"
#include "trackcache.h"
#include "queuestate.h"

#include <QCoreApplication>
#include <algorithm>
#include <QSqlQuery>
#include <QVariant>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <thread>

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

PlaylistEntry entry(const QString &source, const QString &path, const QString &title = QString())
{
    PlaylistEntry e;
    e.ref = {source, path, title, QStringLiteral("Artist")};
    e.durationSeconds = 100;
    return e;
}

QStringList paths(const QVector<PlaylistEntry> &entries)
{
    QStringList result;
    for (const PlaylistEntry &e : entries) result.append(e.ref.path);
    return result;
}

void testPlaylists(const QString &dbPath)
{
    PlaylistStore store(dbPath);
    CHECK(store.isOpen());
    CHECK(store.playlists().isEmpty());
    CHECK(store.create(QStringLiteral("  ")) == -1);
    const qint64 a = store.create(QStringLiteral("Road trip"));
    const qint64 b = store.create(QStringLiteral("alpha"));
    CHECK(a > 0 && b > 0 && a != b);
    QVector<PlaylistInfo> lists = store.playlists();
    CHECK(lists.size() == 2 && lists.at(0).name == "alpha" && lists.at(1).name == "Road trip"); // case-insensitive order

    // Local and SFTP entries mix; duplicates are allowed.
    CHECK(store.append(a, {entry(QString(), "/m/1.mp3", "One"), entry("src-1", "/srv/2.flac", "Two"), entry(QString(), "/m/3.mp3", "Three"),
                           entry(QString(), "/m/1.mp3", "One")}));
    CHECK(paths(store.entries(a)) == (QStringList{"/m/1.mp3", "/srv/2.flac", "/m/3.mp3", "/m/1.mp3"}));
    CHECK(store.entries(a).at(1).ref.sourceId == "src-1" && store.entries(a).at(1).ref.title == "Two");
    CHECK(!store.append(9999, {entry(QString(), "/x.mp3")})); // unknown playlist

    // Reorder
    CHECK(store.move(a, 0, 2));
    CHECK(paths(store.entries(a)) == (QStringList{"/srv/2.flac", "/m/3.mp3", "/m/1.mp3", "/m/1.mp3"}));
    CHECK(store.move(a, 3, 0));
    CHECK(paths(store.entries(a)) == (QStringList{"/m/1.mp3", "/srv/2.flac", "/m/3.mp3", "/m/1.mp3"}));
    CHECK(store.entries(a).at(1).ref.sourceId == "src-1");
    CHECK(!store.move(a, 0, 9) && !store.move(a, -1, 0));
    CHECK(store.move(a, 1, 1));

    // Remove one entry; positions stay contiguous so appending still works
    CHECK(store.removeAt(a, 0));
    CHECK(store.entries(a).size() == 3);
    CHECK(!store.removeAt(a, 3));
    CHECK(store.append(a, {entry(QString(), "/m/9.mp3")}));
    CHECK(store.entries(a).last().ref.path == "/m/9.mp3" && store.entries(a).size() == 4);
    CHECK(store.playlists().last().count == 4);

    // Rename / delete
    CHECK(store.rename(a, QStringLiteral("Trip")));
    CHECK(store.name(a) == "Trip");
    CHECK(!store.rename(a, QStringLiteral("")));
    CHECK(!store.rename(9999, QStringLiteral("x")));
    CHECK(store.remove(a));
    CHECK(store.entries(a).isEmpty() && store.name(a).isEmpty());
    CHECK(!store.remove(a));
    CHECK(store.playlists().size() == 1);

    // Entries whose track is gone are stored by reference; nothing in the store depends on the library
    CHECK(store.append(b, {entry("removed-source", "/gone.mp3", "Gone")}));
    CHECK(store.entries(b).first().ref.title == "Gone");
}

void testPersistence(const QString &dbPath)
{
    PlaylistStore store(dbPath);
    CHECK(store.playlists().size() == 1 && store.playlists().first().name == "alpha" && store.playlists().first().count == 1);
}

// A database made by version 0.2 only has the tracks table: opening it adds the playlist tables and keeps the tracks.
void testMigration(const QString &dbPath)
{
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "legacy");
        db.setDatabaseName(dbPath);
        CHECK(db.open());
        QSqlQuery q(db);
        CHECK(q.exec("CREATE TABLE tracks (source TEXT NOT NULL, path TEXT NOT NULL, size INTEGER, mtime INTEGER, title TEXT, "
                     "artist TEXT, album TEXT, number INTEGER, duration INTEGER, PRIMARY KEY (source, path))"));
        CHECK(q.exec("INSERT INTO tracks (source, path, title) VALUES ('s', '/p.mp3', 'T')"));
        db.close();
    }
    QSqlDatabase::removeDatabase("legacy");
    {
        PlaylistStore store(dbPath);
        CHECK(store.isOpen());
        CHECK(store.create("New") > 0);
    }
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "check");
        db.setDatabaseName(dbPath);
        CHECK(db.open());
        QSqlQuery q(db);
        CHECK(q.exec("SELECT COUNT(*) FROM tracks") && q.next() && q.value(0).toInt() == 1);
        CHECK(q.exec("PRAGMA user_version") && q.next() && q.value(0).toInt() == 1);
        db.close();
    }
    QSqlDatabase::removeDatabase("check");
    PlaylistStore again(dbPath); // opening twice is harmless
    CHECK(again.isOpen() && again.playlists().size() == 1);
}

void testQueueState()
{
    QueueState state;
    state.items = {{QString(), "/m/a.mp3", "A", "X", 2}, {"src", "/srv/b \"q\".flac", "B\nline", "Y", 1}, {QString(), "/m/c.mp3", "C", "", 0}};
    state.index = 1;
    state.positionMs = 123456;
    state.shuffle = true;
    state.repeat = 2;
    const QueueState back = parseQueue(serializeQueue(state));
    CHECK(back.items.size() == 3 && back.index == 1 && back.positionMs == 123456 && back.shuffle && back.repeat == 2);
    CHECK(back.items.at(0).origin == 2 && back.items.at(2).origin == 0);
    CHECK(back.items.at(1).sourceId == "src" && back.items.at(1).path == "/srv/b \"q\".flac" && back.items.at(1).title == "B\nline");

    // Garbage and out-of-range values are repaired, never trusted
    CHECK(parseQueue("").items.isEmpty() && parseQueue("not json").index == -1 && parseQueue("[1,2]").items.isEmpty());
    const QueueState bad = parseQueue("{\"items\":[{\"p\":\"/a.mp3\"},{\"p\":\"\"},{\"x\":1},{\"p\":\"/b.mp3\"}],\"index\":99,\"position\":-5,\"repeat\":7}");
    CHECK(bad.items.size() == 2 && bad.index == 1 && bad.positionMs == 0 && bad.repeat == 0);
    CHECK(parseQueue("{\"items\":[],\"index\":3}").index == -1);
    CHECK(parseQueue("{\"items\":[{\"p\":\"/a.mp3\"}],\"index\":-4}").index == 0);

    // Missing tracks are skipped when moving through the queue
    const QVector<bool> available{true, false, false, true, false};
    CHECK(nextPlayableIndex(available, 0, 1, false) == 3);
    CHECK(nextPlayableIndex(available, 3, 1, false) == -1);
    CHECK(nextPlayableIndex(available, 3, 1, true) == 0);
    CHECK(nextPlayableIndex(available, 3, -1, false) == 0);
    CHECK(nextPlayableIndex(available, 0, -1, false) == -1);
    CHECK(nextPlayableIndex(available, 0, -1, true) == 3);
    CHECK(nextPlayableIndex(QVector<bool>{true}, 0, 1, true) == -1); // only the current track
    CHECK(nextPlayableIndex(QVector<bool>{false, false}, 0, 1, true) == -1);
    CHECK(nextPlayableIndex(QVector<bool>{}, 0, 1, true) == -1);
    CHECK(nextPlayableIndex(available, 1, 1, false) == 3); // starting from a missing current track
}

void testRepeat()
{
    const QVector<bool> all{true, true, true};
    // repeat off: the queue ends after the last track, buttons stop at the ends
    CHECK(advanceIndex(all, 0, 1, 0, false) == 1);
    CHECK(advanceIndex(all, 2, 1, 0, false) == -1);
    CHECK(advanceIndex(all, 2, 1, 0, true) == -1);
    CHECK(advanceIndex(all, 0, -1, 0, true) == -1);
    // repeat all: wraps both ways, ended tracks and buttons alike
    CHECK(advanceIndex(all, 2, 1, 1, false) == 0);
    CHECK(advanceIndex(all, 2, 1, 1, true) == 0);
    CHECK(advanceIndex(all, 0, -1, 1, true) == 2);
    // repeat one: a track that ends repeats; the next/previous buttons still move on
    CHECK(advanceIndex(all, 1, 1, 2, false) == 1);
    CHECK(advanceIndex(all, 2, 1, 2, false) == 2);
    CHECK(advanceIndex(all, 1, 1, 2, true) == 2);
    CHECK(advanceIndex(all, 2, 1, 2, true) == 0);
    CHECK(advanceIndex(all, 0, -1, 2, true) == 2);
    // a single track
    const QVector<bool> one{true};
    CHECK(advanceIndex(one, 0, 1, 0, false) == -1);
    CHECK(advanceIndex(one, 0, 1, 1, false) == 0);
    CHECK(advanceIndex(one, 0, 1, 2, false) == 0);
    CHECK(advanceIndex(one, 0, 1, 1, true) == 0);
    // missing tracks are skipped; a missing current track does not repeat
    const QVector<bool> gaps{true, false, true};
    CHECK(advanceIndex(gaps, 0, 1, 0, false) == 2);
    CHECK(advanceIndex(gaps, 2, 1, 1, false) == 0);
    CHECK(advanceIndex(gaps, 1, 1, 2, false) == 2);
    CHECK(advanceIndex(QVector<bool>{false, false}, 0, 1, 1, false) == -1);
    CHECK(advanceIndex(QVector<bool>{false, true}, 1, 1, 1, false) == 1);
    CHECK(advanceIndex(QVector<bool>{}, 0, 1, 1, false) == -1);
    CHECK(advanceIndex(all, -1, 1, 1, false) == -1 && advanceIndex(all, 3, 1, 1, false) == -1);
}

void testShuffle()
{
    const QVector<int> order = shuffleOrder(10, 4, 42);
    CHECK(order.size() == 10 && order.first() == 4); // the playing track stays first
    QVector<int> sorted = order;
    std::sort(sorted.begin(), sorted.end());
    bool permutation = true;
    for (int i = 0; i < 10; ++i) permutation = permutation && sorted.at(i) == i;
    CHECK(permutation);
    CHECK(shuffleOrder(10, 4, 42) == order);                // deterministic for a seed
    bool different = false;
    for (quint32 seed = 1; seed < 20; ++seed) different = different || shuffleOrder(10, 4, seed) != order;
    CHECK(different);
    CHECK(shuffleOrder(0, 0, 1).isEmpty());
    CHECK(shuffleOrder(1, 0, 1) == QVector<int>{0});
    CHECK(shuffleOrder(3, 7, 1).size() == 3);                // keep out of range: plain shuffle

    // Turning shuffle on stores each item's original position + 1; turning it off restores the order.
    QVector<int> origin(10);
    for (int k = 0; k < 10; ++k) origin[k] = order.at(k) + 1; // item now at k came from position order[k]
    const QVector<int> restore = unshuffleOrder(origin);
    bool restored = true;
    for (int k = 0; k < 10; ++k) restored = restored && order.at(restore.at(k)) == k;
    CHECK(restored);
    // an item removed while shuffled, one added: the added one goes last, the others keep their original order
    QVector<int> edited = origin;
    edited.remove(3);
    edited.append(0);
    const QVector<int> after = unshuffleOrder(edited);
    CHECK(after.size() == 10 && after.last() == 9);
    int previous = 0;
    bool ascending = true;
    for (int k = 0; k + 1 < after.size(); ++k) {
        ascending = ascending && edited.at(after.at(k)) > previous;
        previous = edited.at(after.at(k));
    }
    CHECK(ascending);
    // several items without a position keep their relative order
    CHECK(unshuffleOrder(QVector<int>{0, 2, 0, 1}) == (QVector<int>{3, 1, 0, 2}));
    CHECK(unshuffleOrder(QVector<int>{}).isEmpty());
}

void testM3u()
{
    CHECK(sftpUri("host.example", 22, "/music/a b/ü#.mp3") == "sftp://host.example/music/a%20b/%C3%BC%23.mp3");
    CHECK(sftpUri("host.example", 2222, "rel/x.mp3") == "sftp://host.example:2222/rel/x.mp3");
    CHECK(sftpUri("2001:db8::1", 2222, "/x.mp3") == "sftp://[2001:db8::1]:2222/x.mp3");
    CHECK(sftpUri("fe80::1%wlan0", 22, "/x.mp3") == "sftp://[fe80::1%25wlan0]/x.mp3");
    CHECK(sftpUri("2001:db8::1", 22, "/x.mp3") == "sftp://[2001:db8::1]/x.mp3");
    CHECK(!sftpUri("h", 22, "/a@b/c").contains("@h") && sftpUri("h", 22, "/a@b/c") == "sftp://h/a%40b/c"); // no user name part

    QVector<M3uEntry> entries;
    entries.append({"/home/u/Music/a.mp3", "Song", "Band", 215});
    entries.append({"sftp://h/x.flac", "Evil\n#EXTINF:1,injected\r\n/etc/passwd", "A\tB", 0});
    entries.append({"/bad\nname.mp3", "Skipped", "", 10});
    entries.append({QString(), "No location", "", 10});
    entries.append({"/m/only-title.mp3", "T", "", 61});
    const QString text = QString::fromUtf8(buildM3u8(entries));
    const QStringList lines = text.split('\n');
    CHECK(lines.first() == "#EXTM3U");
    CHECK(lines.contains("#EXTINF:215,Band - Song") && lines.contains("/home/u/Music/a.mp3"));
    CHECK(lines.contains("#EXTINF:-1,A B - Evil #EXTINF:1,injected  /etc/passwd"));
    CHECK(!lines.contains("/etc/passwd") && !lines.contains("#EXTINF:1,injected"));
    CHECK(!text.contains("Skipped") && !text.contains("No location"));
    CHECK(lines.contains("#EXTINF:61,T") && lines.contains("/m/only-title.mp3"));
    CHECK(text.endsWith('\n'));
    CHECK(buildM3u8({}) == "#EXTM3U\n");

    CHECK(m3uFileName("Road trip") == "Road trip.m3u8");
    CHECK(m3uFileName("../../etc/passwd") == "_.._etc_passwd.m3u8");
    CHECK(!m3uFileName("a/b\\c:d*e?f\"g<h>i|j").contains('/') && !m3uFileName("a/b\\c:d*e?f\"g<h>i|j").contains('\\'));
    CHECK(m3uFileName("a/b") == "a_b.m3u8");
    CHECK(m3uFileName("...") == "playlist.m3u8" && m3uFileName("") == "playlist.m3u8" && m3uFileName("  ") == "playlist.m3u8");
    CHECK(m3uFileName(".hidden") == "hidden.m3u8");
    CHECK(m3uFileName("tab\there\nnewline") == "tab_here_newline.m3u8");
    CHECK(m3uFileName(QString(300, 'x')).size() == 100 + 5);
}
}

// The scan cache and the playlists share one database file; writes from both at once must all succeed.
void testSharedDatabaseWrites(const QString &path)
{
    std::atomic<int> cacheFailures(0);
    qint64 id = 0;
    {
        PlaylistStore store(path);
        CHECK(store.isOpen());
        id = store.create("Shared");
    }
    std::thread scan([&] {
        TrackCache cache(path);
        if (!cache.isOpen()) { ++cacheFailures; return; }
        for (int round = 0; round < 40; ++round) {
            QVector<LocalTrack> batch;
            for (int i = 0; i < 50; ++i) {
                LocalTrack t;
                t.path = QString("/m/%1/%2.mp3").arg(round).arg(i);
                t.title = "T";
                batch.append(t);
            }
            if (!cache.store("srv", batch)) ++cacheFailures;
        }
    });
    int appendFailures = 0;
    PlaylistStore store(path);
    for (int i = 0; i < 40; ++i) {
        if (!store.append(id, {entry("", QString("/p/%1.mp3").arg(i))})) ++appendFailures;
    }
    scan.join();
    CHECK(cacheFailures == 0);
    CHECK(appendFailures == 0);
    CHECK(store.entries(id).size() == 40);
    CHECK(TrackCache(path).load("srv").size() == 2000);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    const QString db = dir.path() + "/library.sqlite";
    testPlaylists(db);
    testPersistence(db);
    testMigration(dir.path() + "/legacy.sqlite");
    testSharedDatabaseWrites(dir.path() + "/shared.sqlite");
    testQueueState();
    testRepeat();
    testShuffle();
    testM3u();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("tst_playlists: all checks passed\n");
    return 0;
}
