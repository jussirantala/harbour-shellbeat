// Exercise the real browsing API against synthetic cache rows, with no SSH connections.
#include "library.h"
#include "trackcache.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

namespace {
LocalTrack track(const QString &path, const QString &title, const QString &artist,
                 const QString &album, const QString &albumArtist, int number)
{
    LocalTrack t;
    t.path = path;
    t.title = title;
    t.artist = artist;
    t.album = album;
    t.albumArtist = albumArtist;
    t.number = number;
    t.hasAudioProperties = true;
    t.durationSeconds = 120;
    t.year = 2006;
    return t;
}

QStringList paths(const QVariantList &items)
{
    QStringList result;
    for (const QVariant &item : items) result.append(item.toMap().value("path").toString());
    return result;
}
}

int main(int argc, char **argv)
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    CHECK(qputenv("XDG_CONFIG_HOME", (directory.path() + "/config").toUtf8()));
    CHECK(qputenv("XDG_DATA_HOME", (directory.path() + "/data").toUtf8()));
    CHECK(qputenv("XDG_CACHE_HOME", (directory.path() + "/cache").toUtf8()));
    QCoreApplication app(argc, argv);
    app.setApplicationName("tst_library");
    CHECK(AppSettings::filePath().startsWith(directory.path() + QLatin1Char('/')));
    CHECK(SourceStore::dataDirectory().startsWith(directory.path() + QLatin1Char('/')));
    SftpSource main, copy;
    main.id = SourceStore::newId();
    copy.id = SourceStore::newId();
    SourceStore::saveSources({main, copy});
    const LocalTrack first = track("/mix/1.mp3", "Opening song", "Singer", "The Mix", "Various Artists", 1);
    const LocalTrack second = track("/mix/2.mp3", "Final song", "Guest", "THE MIX", "Various Artists", 2);
    const LocalTrack other = track("/other/1.mp3", "Different song", "Band", "The Mix", "", 1);
    const LocalTrack laterAlbum = track("/later/1.mp3", "Another song", "Singer", "Z Album", "", 1);
    LocalTrack duplicate = first;
    duplicate.path = "/copy/1.mp3";
    duplicate.bitrate = 24;
    LocalTrack best = first;
    best.bitrate = 32;
    {
        TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
        CHECK(cache.isOpen());
        CHECK(cache.store(main.id, {laterAlbum, second, other, best}));
        CHECK(cache.store(copy.id, {duplicate}));
    }

    Library library;
    CHECK(!library.scanning());
    CHECK(library.trackCount() == 4 && library.duplicatesHidden() == 1);
    CHECK(library.allAlbums().size() == 3);
    const QVariantList found = library.allAlbums("Final song");
    CHECK(found.size() == 1);
    const QVariantMap summary = found.first().toMap();
    const QString key = summary.value("albumKey").toString();
    CHECK(!key.isEmpty() && summary.value("tracks").toInt() == 2);
    CHECK(summary.value("artistLabel").toString() == "Various Artists");
    CHECK(library.allAlbums("Various Artists") == found);
    CHECK(library.albums("Guest") == found && library.albums("Singer").size() == 2);
    CHECK(library.artists("Guest").value(0).toMap().value("albums").toInt() == 1);
    CHECK(library.albumYear(key) == 2006 && library.coverFor(key) == summary.value("cover").toString());
    CHECK(library.infoFor(main.id, second.path).value("albumKey").toString() == key);
    CHECK(library.infoFor(copy.id, duplicate.path).value("albumKey").toString() == key);
    CHECK(paths(library.tracks(key)) == (QStringList{first.path, second.path}));

    // These are the same selections supplied by the album and artist row menus to the playlist picker.
    const QVariantList album = library.albumItems(key);
    const QVariantList artist = library.artistItems("Singer");
    CHECK(paths(album) == (QStringList{first.path, second.path}));
    CHECK(paths(artist) == (QStringList{first.path, laterAlbum.path}));
    CHECK(paths(library.artistItems("Guest")) == QStringList{second.path}); // single-album artist
    library.saveQueue(library.artistItems("Band"), 0, 0, false, 0);
    const QVariantMap queueBefore = library.loadQueue();
    CHECK(!queueBefore.value("items").toList().isEmpty());
    const double playlist = library.createPlaylist("Group selections");
    CHECK(playlist > 0);
    CHECK(library.addToPlaylist(playlist, album));
    CHECK(library.addToPlaylist(playlist, artist));
    // The overlap is deliberately appended twice; hiding library copies does not dedupe playlist entries.
    const QStringList expected{first.path, second.path, first.path, laterAlbum.path};
    CHECK(paths(library.playlistEntries(playlist)) == expected);
    CHECK(library.loadQueue() == queueBefore);

    library.setSourceEnabled(main.id, false);
    CHECK(!library.scanning() && library.allAlbums().size() == 1);
    CHECK(paths(library.tracks(key)) == QStringList{duplicate.path});
    CHECK(library.addToPlaylist(playlist, library.albumItems(key)));
    CHECK(paths(library.playlistEntries(playlist)) == expected + QStringList{duplicate.path});
    CHECK(library.loadQueue() == queueBefore);
    library.setSourceEnabled(main.id, true);
    library.setHideDuplicates(false);
    CHECK(library.tracks(key).size() == 3 && library.duplicatesHidden() == 0);
    std::puts("tst_library: all checks passed");
    return 0;
}
