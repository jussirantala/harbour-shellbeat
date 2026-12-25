// Exercise the real browsing API against synthetic cache rows, with no SSH connections.
#include "library.h"
#include "sourceconnect.h"
#include "trackcache.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTimer>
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
    CHECK(qputenv("HOME", (directory.path() + "/home").toUtf8())); // playlist exports go to $HOME/Documents
    QCoreApplication app(argc, argv);
    app.setApplicationName("tst_library");
    CHECK(AppSettings::filePath().startsWith(directory.path() + QLatin1Char('/')));
    CHECK(SourceStore::dataDirectory().startsWith(directory.path() + QLatin1Char('/')));
    SftpSource main, copy;
    main.id = SourceStore::newId();
    copy.id = SourceStore::newId();
    SourceStore::saveSources({main, copy});
    const LocalTrack first = track("/mix/CD 1/1.mp3", "Opening song", "Singer", "The Mix", "Various Artists", 1);
    const LocalTrack second = track("/mix/Disc 2/2.mp3", "Final song", "Guest", "THE MIX", "Various Artists", 1);
    const LocalTrack other = track("/other/1.mp3", "Different song", "Band", "The Mix", "", 1);
    LocalTrack release = track("/different-mix/1.mp3", "Opening song", "Singer", "The Mix", "Various Artists", 1);
    release.year = 2010; // a known different year keeps the same-titled release in another folder apart
    const LocalTrack explicitCredit = track("/explicit/1.mp3", "Explicit credit song", "Lead", "The Mix", "Lead", 1);
    const LocalTrack noCredit = track("/no-credit/1.mp3", "No credit song", "Solo", "The Mix", "", 1);
    const LocalTrack laterAlbum = track("/later/1.mp3", "Another song", "Singer", "Z Album", "", 1);
    // The same song on the same-titled album in two folders, as one server has it: no year, no length, only sizes known.
    const auto unknownLength = [](LocalTrack t, qint64 size) { t.year = 0; t.durationSeconds = 0; t.size = size; return t; };
    const LocalTrack stoneA = unknownLength(track("/upload/Classic Soul/Aaron Neville - Tell It Like It Is.mp3", "Tell It Like It Is",
                                                  "Aaron Neville", "The Rolling Stone Magazines 50", "", 0), 4352000);
    const LocalTrack stoneB = unknownLength(track("/upload/The Rolling Stone Magazines 500 Greatest Songs Of All Time/381 - Aaron Neville - Tell It Like It Is.mp3",
                                                  "Tell It Like It Is", "Aaron Neville", "The Rolling Stone Magazines 50", "", 0), 4432246);
    LocalTrack yearOne = track("/years/a/1.mp3", "Year one song", "Yearly", "Yearbook", "", 1);
    LocalTrack yearTwo = track("/years/b/1.mp3", "Year two song", "Yearly", "Yearbook", "", 1);
    yearOne.year = 1999;
    yearTwo.year = 2005;
    const LocalTrack hitsA = track("/hits/a/1.mp3", "Hit A", "Hitter A", "Greatest Hits", "", 1);
    const LocalTrack hitsB = track("/hits/b/1.mp3", "Hit B", "Hitter B", "Greatest Hits", "", 1);
    const LocalTrack discOne = track("/discs/Box/CD 1/1.mp3", "Disc one song", "Disc Artist", "Disc Album", "", 1);
    const LocalTrack discTwo = track("/discs/Box/CD 2/1.mp3", "Disc two song", "Disc Artist", "Disc Album", "", 1);
    LocalTrack duplicate = first;
    duplicate.path = "/mix/CD 1/1.mp3";
    duplicate.bitrate = 24;
    LocalTrack best = first;
    best.bitrate = 32;
    {
        TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
        CHECK(cache.isOpen());
        CHECK(cache.store(main.id, {laterAlbum, second, other, best, release, explicitCredit, noCredit,
                                 stoneA, stoneB, yearOne, yearTwo, hitsA, hitsB, discOne, discTwo}));
        CHECK(cache.store(copy.id, {duplicate}));
    }

    Library library;
    CHECK(!library.scanning());
    CHECK(library.trackCount() == 14 && library.duplicatesHidden() == 2);
    CHECK(library.allAlbums().size() == 12);
    const QVariantList found = library.allAlbums("Final song");
    CHECK(found.size() == 1);
    const QVariantMap summary = found.first().toMap();
    const QString key = summary.value("albumKey").toString();
    CHECK(!key.isEmpty() && summary.value("tracks").toInt() == 2);
    CHECK(summary.value("artistLabel").toString() == "Various Artists");
    CHECK(library.allAlbums("Various Artists").size() == 2);
    CHECK(library.albums("Guest") == found && library.albums("Singer").size() == 3);
    CHECK(library.artists("Guest").value(0).toMap().value("albums").toInt() == 1);
    // Artist rows are keyed by a group id the pages hand back; plain names in any case resolve to the same artist.
    {
        const QVariantList rows = library.artists("singer");
        CHECK(rows.size() == 1);
        const QVariantMap row = rows.first().toMap();
        CHECK(row.value("label").toString() == "Singer" && row.value("tracks").toInt() == 3);
        CHECK(library.albums(row.value("name").toString()) == library.albums("Singer"));
        CHECK(library.albums("SINGER") == library.albums("Singer"));
        CHECK(paths(library.artistItems(row.value("name").toString())) == paths(library.artistItems("sInGeR")));
        CHECK(library.artists("  SINGER ").size() == 1);
        CHECK(library.albums("No such artist").isEmpty());
    }
    CHECK(library.albumYear(key) == 2006 && library.coverFor(key) == summary.value("cover").toString());
    CHECK(library.infoFor(main.id, second.path).value("albumKey").toString() == key);
    CHECK(library.infoFor(copy.id, duplicate.path).value("albumKey").toString() == key);
    CHECK(paths(library.tracks(key)) == (QStringList{first.path, second.path}));

    const QVariantList sameTitle = library.allAlbums("The Mix");
    CHECK(sameTitle.size() == 5);
    CHECK(library.allAlbums("Opening song").size() == 2);
    for (const LocalTrack &t : {release, explicitCredit, noCredit, other}) {
        const QString releaseKey = library.infoFor(main.id, t.path).value("albumKey").toString();
        CHECK(!releaseKey.isEmpty() && releaseKey != key);
        CHECK(paths(library.tracks(releaseKey)) == QStringList{t.path});
        CHECK(paths(library.albumItems(releaseKey)) == QStringList{t.path});
    }
    const QString releaseKey = library.infoFor(main.id, release.path).value("albumKey").toString();
    const double separatePlaylist = library.createPlaylist("Independent release");
    CHECK(separatePlaylist > 0 && library.addToPlaylist(separatePlaylist, library.albumItems(releaseKey)));
    CHECK(paths(library.playlistEntries(separatePlaylist)) == QStringList{release.path});

    // Same artist and album title in two folders is one album with one visible track (the first copy ranks equally and sorts first).
    {
        const QVariantList stone = library.albums("Aaron Neville");
        CHECK(stone.size() == 1 && stone.first().toMap().value("tracks").toInt() == 1);
        CHECK(library.artists("Aaron Neville").value(0).toMap().value("albums").toInt() == 1);
        const QString stoneKey = stone.first().toMap().value("albumKey").toString();
        CHECK(paths(library.tracks(stoneKey)) == QStringList{stoneA.path});
        CHECK(library.infoFor(main.id, stoneB.path).value("albumKey").toString() == stoneKey);
        CHECK(library.coverFor(stoneKey).startsWith("image://cover/"));
        // Known different years, different artists: separate albums. Disc subfolders: one album.
        CHECK(library.albums("Yearly").size() == 2 && library.artists("Yearly").value(0).toMap().value("albums").toInt() == 2);
        CHECK(library.albums("Hitter A").size() == 1 && library.albums("Hitter B").size() == 1);
        CHECK(library.albums("Hitter A").first().toMap().value("albumKey") != library.albums("Hitter B").first().toMap().value("albumKey"));
        CHECK(library.albums("Disc Artist").size() == 1 && library.albums("Disc Artist").first().toMap().value("tracks").toInt() == 2);
    }

    // These are the same selections supplied by the album and artist row menus to the playlist picker.
    const QVariantList album = library.albumItems(key);
    const QVariantList artist = library.artistItems("Singer");
    CHECK(paths(album) == (QStringList{first.path, second.path}));
    CHECK(paths(artist) == (QStringList{release.path, first.path, laterAlbum.path}));
    CHECK(paths(library.artistItems("Guest")) == QStringList{second.path}); // single-album artist
    library.saveQueue(library.artistItems("Band"), 0, 0, false, 0);
    const QVariantMap queueBefore = library.loadQueue();
    CHECK(!queueBefore.value("items").toList().isEmpty());
    const double playlist = library.createPlaylist("Group selections");
    CHECK(playlist > 0);
    CHECK(library.addToPlaylist(playlist, album));
    CHECK(library.addToPlaylist(playlist, artist));
    // The overlap is deliberately appended twice; hiding library copies does not dedupe playlist entries.
    const QStringList expected{first.path, second.path, release.path, first.path, laterAlbum.path};
    CHECK(paths(library.playlistEntries(playlist)) == expected);
    CHECK(library.loadQueue() == queueBefore);

    CHECK(library.canDownloadTrack(main.id, first.path));
    CHECK(!library.canDownloadTrack("removed-source", first.path));
    CHECK(!library.canDownloadTrack(main.id, "/missing.mp3"));
    CHECK(!library.downloadTrack(main.id, first.path, directory.path()).isEmpty()); // outside permitted roots
    CHECK(!library.downloading());
    // Download as MP3 is offered only for a non-MP3 track of a server whose ffmpeg has the MP3 encoder: never here.
    {
        const QVariantMap options = library.downloadOptions(main.id, first.path);
        CHECK(!options.value("mp3").toBool() && !options.value("checking").toBool() && options.value("mp3Label").toString().isEmpty());
        CHECK(options.value("originalFileName").toString() == "1.mp3" && options.value("originalLabel").toString().startsWith("Original (MP3"));
        CHECK(library.downloadOptions(QString(), "/local/song.flac").value("originalFileName").toString() == "song.flac");
        CHECK(!library.downloadOptions(QString(), "/local/song.flac").value("mp3").toBool());
        CHECK(!library.downloadOptions("removed-source", first.path).value("mp3").toBool());
        CHECK(!library.downloadTrack(main.id, first.path, directory.path(), true).isEmpty() && !library.downloading());
        CHECK(!library.downloadTrack(QString(), "/local/song.flac", directory.path(), true).isEmpty() && !library.downloading());
    }
    library.setSourceEnabled(main.id, false);
    CHECK(!library.canDownloadTrack(main.id, first.path));
    CHECK(!library.downloadTrack(main.id, first.path, directory.path()).isEmpty() && !library.downloading());
    CHECK(!library.scanning() && library.allAlbums().size() == 1);
    const QString copyKey = library.infoFor(copy.id, duplicate.path).value("albumKey").toString();
    CHECK(!copyKey.isEmpty() && library.tracks(key).isEmpty());
    CHECK(paths(library.tracks(copyKey)) == QStringList{duplicate.path});
    CHECK(library.addToPlaylist(playlist, library.albumItems(copyKey)));
    // Entries of the switched-off source stay stored but are not listed; positions are the stored ones.
    CHECK(paths(library.playlistEntries(playlist)) == QStringList{duplicate.path});
    CHECK(library.playlistEntries(playlist).first().toMap().value("position").toInt() == expected.size());
    CHECK(library.loadQueue() == queueBefore);
    library.setSourceEnabled(main.id, true);
    CHECK(paths(library.playlistEntries(playlist)) == expected + QStringList{duplicate.path});
    CHECK(library.isSwitchedOff(copy.id, duplicate.path) == false && library.isSwitchedOff("removed-source", "/x") == false);
    // Playlists whose entries all come from a switched-off source are hidden, not deleted.
    {
        const auto listedCount = [&](double id) {
            for (const QVariant &row : library.playlists()) {
                if (row.toMap().value("id").toDouble() == id) return row.toMap().value("count").toInt();
            }
            return -1;
        };
        const auto entry = [](const QString &source, const QString &path) { return QVariantMap{{"source", source}, {"path", path}}; };
        const double emptyList = library.createPlaylist("Nothing in it");
        const double onlyMain = library.createPlaylist("Only main");
        CHECK(library.addToPlaylist(onlyMain, QVariantList{entry(main.id, other.path)}));
        const double missingFile = library.createPlaylist("Missing file");
        CHECK(library.addToPlaylist(missingFile, QVariantList{entry(copy.id, "/gone/missing.mp3")}));
        const double mixed = library.createPlaylist("Mixed");
        CHECK(library.addToPlaylist(mixed, QVariantList{entry(main.id, other.path), entry(copy.id, duplicate.path),
                                                       entry(main.id, explicitCredit.path), entry(copy.id, "/gone/missing.mp3")}));
        CHECK(listedCount(onlyMain) == 1 && listedCount(mixed) == 4 && listedCount(emptyList) == 0);
        const int allPlaylists = library.playlists().size();

        library.setSourceEnabled(main.id, false);
        CHECK(library.isSwitchedOff(main.id, other.path) && !library.isSwitchedOff(copy.id, duplicate.path));
        CHECK(listedCount(onlyMain) == -1 && library.playlists().size() == allPlaylists - 2); // it and "Independent release"
        CHECK(listedCount(emptyList) == 0);       // an empty playlist stays
        CHECK(listedCount(missingFile) == 1);     // unavailable for another reason: stays
        CHECK(listedCount(mixed) == 2);           // counts only the listed entries
        CHECK(paths(library.playlistEntries(onlyMain)).isEmpty() && library.playlistName(onlyMain) == "Only main");
        // A playlist with the same name is a new one: nothing is overwritten or merged into the hidden one.
        const double sameName = library.createPlaylist("Only main");
        CHECK(sameName > 0 && sameName != onlyMain && listedCount(sameName) == 0);
        CHECK(library.addToPlaylist(sameName, QVariantList{entry(copy.id, duplicate.path)}));
        CHECK(listedCount(sameName) == 1 && listedCount(onlyMain) == -1);

        // Reorder and remove by stored position with hidden entries in between.
        QVariantList shown = library.playlistEntries(mixed);
        CHECK((paths(shown) == QStringList{duplicate.path, "/gone/missing.mp3"}));
        CHECK(shown.at(0).toMap().value("position").toInt() == 1 && shown.at(1).toMap().value("position").toInt() == 3);
        CHECK(library.movePlaylistEntry(mixed, shown.at(1).toMap().value("position").toInt(), shown.at(0).toMap().value("position").toInt()));
        CHECK((paths(library.playlistEntries(mixed)) == QStringList{"/gone/missing.mp3", duplicate.path}));
        CHECK(library.removeFromPlaylist(mixed, library.playlistEntries(mixed).first().toMap().value("position").toInt()));
        CHECK(paths(library.playlistEntries(mixed)) == QStringList{duplicate.path});
        // Exporting writes every entry, also those of the switched-off source.
        const QVariantMap exported = library.exportPlaylist(mixed);
        CHECK(exported.value("ok").toBool());
        QFile file(exported.value("path").toString());
        CHECK(file.open(QIODevice::ReadOnly));
        CHECK(file.readAll().count("#EXTINF:") == 3);

        library.setSourceEnabled(main.id, true);
        CHECK(listedCount(onlyMain) == 1 && library.playlists().size() == allPlaylists + 1);
        CHECK((paths(library.playlistEntries(mixed)) == QStringList{other.path, duplicate.path, explicitCredit.path}));
        for (double id : {emptyList, onlyMain, missingFile, mixed, sameName}) CHECK(library.deletePlaylist(id));
    }
    library.setHideDuplicates(false);
    CHECK(library.tracks(key).size() == 2 && library.tracks(copyKey).size() == 1 && library.duplicatesHidden() == 0);
    // A settings change while the indexing worker owns a snapshot must invalidate that snapshot.
    const QString music = directory.path() + "/synthetic-music";
    CHECK(QDir().mkpath(music));
    const QString config = directory.path() + "/config";
    CHECK(QDir().mkpath(config));
    QFile userDirs(config + "/user-dirs.dirs");
    CHECK(userDirs.open(QIODevice::WriteOnly));
    const QString downloads = QDir(directory.path()).filePath("synthetic-downloads");
    CHECK(QDir().mkpath(downloads));
    CHECK(userDirs.write("XDG_MUSIC_DIR=\"" + music.toUtf8() + "\"\nXDG_DOWNLOAD_DIR=\"" + downloads.toUtf8() + "\"\n") > 0);
    userDirs.close();
    CHECK(QStandardPaths::writableLocation(QStandardPaths::MusicLocation) == music);
    QFile fixture(music + "/Synthetic scan track.wav");
    CHECK(fixture.open(QIODevice::WriteOnly));
    const QByteArray original("fake audio\0with binary bytes\xff", 29);
    CHECK(fixture.write(original) == original.size());
    fixture.close();
    library.setSourceEnabled(main.id, false);
    library.setSourceEnabled(copy.id, false);
    int publications = 0;
    bool indexingSeen = false;
    QEventLoop loop;
    QObject::connect(&library, &Library::scanChanged, &loop, [&] {
        if (library.indexingScan() && !indexingSeen) {
            indexingSeen = true;
            // Enabling a cached remote while building a local-only result needs no remote connection.
            library.setSourceEnabled(copy.id, true);
            library.setHideDuplicates(true);
        }
        if (!library.scanning()) loop.quit();
    });
    bool publishedLatest = false;
    QObject::connect(&library, &Library::libraryChanged, &loop, [&] {
        ++publications;
        publishedLatest = library.isAvailable(copy.id, duplicate.path) && !library.isAvailable(main.id, first.path)
            && library.isAvailable(QString(), fixture.fileName());
    });
    CHECK(library.addFolder(music));
    CHECK(library.scanning() && library.trackCount() == 0);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    loop.exec();
    CHECK(indexingSeen && !library.scanning());
    CHECK(publications == 1 && publishedLatest && library.trackCount() == 2);
    CHECK(library.artists().size() == 2 && library.allAlbums().size() == 2);
    CHECK(library.artists("Synthetic scan track").size() == 1);
    CHECK(library.loadQueue() == queueBefore);

    CHECK(library.canDownloadTrack(QString(), fixture.fileName()));
    bool pickedDownloads = false;
    for (const QVariant &entry : library.downloadFolders(QString()))
        pickedDownloads = pickedDownloads || entry.toMap().value("path").toString() == downloads;
    CHECK(pickedDownloads);
    {
        QEventLoop copying;
        QObject::connect(&library, &Library::downloadChanged, &copying, [&] { if (!library.downloading()) copying.quit(); });
        CHECK(library.downloadTrack(QString(), fixture.fileName(), downloads).isEmpty());
        CHECK(library.downloading());
        CHECK(!library.downloadTrack(QString(), fixture.fileName(), downloads).isEmpty());
        QTimer::singleShot(5000, &copying, &QEventLoop::quit);
        copying.exec();
        CHECK(!library.downloading() && library.downloadError().isEmpty() && library.downloadProgress() == 1);
        CHECK(library.downloadFileName() == "Synthetic scan track.wav");
        QFile downloaded(QDir(downloads).filePath(library.downloadFileName()));
        CHECK(downloaded.open(QIODevice::ReadOnly) && downloaded.readAll() == original);
    }

    // After a restart the cached index (local and remote tracks) is available at once, and only the local folder is
    // scanned in the background.
    {
        Library restarted;
        CHECK(restarted.scanning()); // the local scan has started
        CHECK(restarted.trackCount() == 2 && restarted.isAvailable(QString(), fixture.fileName()) && restarted.isAvailable(copy.id, duplicate.path));
        QEventLoop restartLoop;
        QObject::connect(&restarted, &Library::scanChanged, &restartLoop, [&] { if (!restarted.scanning()) restartLoop.quit(); });
        QTimer::singleShot(5000, &restartLoop, &QEventLoop::quit);
        restartLoop.exec();
        CHECK(!restarted.scanning() && restarted.trackCount() == 2 && restarted.isAvailable(QString(), fixture.fileName()));
        // A file that is gone after the restart disappears from the cache as well.
        CHECK(QFile::remove(fixture.fileName()));
        restarted.rescan();
        QObject::connect(&restarted, &Library::scanChanged, &restartLoop, [&] { if (!restarted.scanning()) restartLoop.quit(); });
        QTimer::singleShot(5000, &restartLoop, &QEventLoop::quit);
        restartLoop.exec();
        CHECK(!restarted.isAvailable(QString(), fixture.fileName()));
    }
    {
        Library again;
        CHECK(!again.isAvailable(QString(), fixture.fileName()));
        CHECK(again.trackCount() == 1);
    }
    // The Data saver quality preset persists, including 256 and 320 kbps (index 3 = 256, index 4 = 320); unknown values are rejected.
    {
        Library quality;
        CHECK(quality.qualityPreset() == 1); // default stays Balanced (96 kbps)
        quality.setQualityPreset(4);
        quality.setQualityPreset(5);
        quality.setQualityPreset(-1);
        CHECK(quality.qualityPreset() == 4);
    }
    {
        Library reloaded;
        CHECK(reloaded.qualityPreset() == 4);
        reloaded.setQualityPreset(3);
    }
    {
        Library reloaded;
        CHECK(reloaded.qualityPreset() == 3); // 256 kbps is not clamped
        reloaded.setQualityPreset(2);
    }
    {
        Library reloaded;
        CHECK(reloaded.qualityPreset() == 2);
        reloaded.setQualityPreset(1);
    }
    // Old cache rows (NULL MusicBrainz ids) never start a server scan at launch, whether the source is on or off: the
    // local folder is read (and its old rows refreshed) and published without any server work. Server rows are read again
    // by the next scan the user starts.
    {
        SftpSource off, on;
        const QString removedId = SourceStore::newId();
        off.id = SourceStore::newId(); off.name = "legacy-off"; off.host = "198.51.100.10"; off.port = 22;
        on.id = SourceStore::newId(); on.name = "legacy-on"; on.host = "198.51.100.11"; on.port = 22;
        const auto originalSources = SourceStore::loadSources();
        SourceStore::saveSources(originalSources + QVector<SftpSource>{off, on});
        SourceStore::setSourceEnabled(off.id, false);
        const QString cachePath = QDir(SourceStore::dataDirectory()).filePath("library.sqlite");
        const LocalTrack oldOff = track("/legacy/off.mp3", "Off song", "Old", "Old album", "", 1);
        const LocalTrack oldOn = track("/legacy/on.mp3", "On song", "Old", "Old album", "", 2);
        const auto settle = [](Library &library) {
            QEventLoop wait;
            QObject::connect(&library, &Library::scanChanged, &wait, [&] { if (!library.scanning()) wait.quit(); });
            QTimer::singleShot(5000, &wait, &QEventLoop::quit);
            if (library.scanning()) wait.exec();
        };
        CHECK(QFile::exists(music));
        QFile local(music + "/Synthetic startup track.wav");
        CHECK(local.open(QIODevice::WriteOnly));
        local.close();
        {
            Library prepare; // reads the local folder into the cache
            settle(prepare);
            CHECK(prepare.isAvailable(QString(), local.fileName()));
        }
        {
            TrackCache cache(cachePath);
            CHECK(cache.isOpen() && cache.store(off.id, {oldOff}) && cache.store(on.id, {oldOn}) && cache.store(removedId, {oldOn}));
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "legacy-tags");
            db.setDatabaseName(cachePath);
            CHECK(db.open());
            QSqlQuery query(db);
            CHECK(query.prepare("UPDATE tracks SET mbids = NULL WHERE source IN (?, ?, ?, ?)"));
            query.addBindValue(off.id);
            query.addBindValue(on.id);
            query.addBindValue(removedId);
            query.addBindValue(QStringLiteral("")); // the local source is the empty string, not SQL NULL
            CHECK(query.exec());
        }
        QSqlDatabase::removeDatabase("legacy-tags");
        {
            TrackCache cache(cachePath);
            CHECK(cache.load(off.id).value(oldOff.path).needsMetadataRefresh && cache.load(on.id).value(oldOn.path).needsMetadataRefresh);
            CHECK(cache.load(QString()).value(local.fileName()).needsMetadataRefresh);
        }
        QFile newLocal(music + "/New local startup track.wav");
        CHECK(newLocal.open(QIODevice::WriteOnly));
        newLocal.close();
        Library startup;
        int serverProgress = 0, publications = 0;
        bool localPublishedFirst = false;
        QObject::connect(&startup, &Library::sourceProgressChanged, &startup, [&] { ++serverProgress; });
        QObject::connect(&startup, &Library::libraryChanged, &startup, [&] {
            ++publications;
            localPublishedFirst = serverProgress == 0 && startup.isAvailable(QString(), newLocal.fileName());
        });
        CHECK(startup.scanning()); // the local scan only
        CHECK(!startup.isAvailable(QString(), newLocal.fileName()));
        CHECK(startup.isAvailable(on.id, oldOn.path) && !startup.isAvailable(off.id, oldOff.path)); // cached index at once
        CHECK(!startup.isAvailable(removedId, oldOn.path));
        settle(startup);
        CHECK(!startup.scanning() && publications >= 1 && localPublishedFirst);
        CHECK(serverProgress == 0);
        for (const QVariant &entry : startup.sftpSources()) {
            const QVariantMap source = entry.toMap();
            if (source.value("id").toString() == on.id || source.value("id").toString() == off.id)
                CHECK(source.value("lastScan").toString().isEmpty() && source.value("error").toString().isEmpty());
        }
        TrackCache cache(cachePath);
        CHECK(!cache.load(QString()).value(local.fileName()).needsMetadataRefresh); // the local row was refreshed
        CHECK(cache.load(on.id).value(oldOn.path).needsMetadataRefresh && cache.load(off.id).value(oldOff.path).needsMetadataRefresh);
        CHECK(cache.removeSource(on.id) && cache.removeSource(off.id) && cache.removeSource(removedId));
        SourceStore::saveSources(originalSources);
        CHECK(QFile::remove(local.fileName()) && QFile::remove(newLocal.fileName()));
    }
    // Spellings that differ only in punctuation, spacing or a "- Topic" suffix are one artist in the lists, in search, and in
    // the whole-artist selections that playlists and the multi-select use.
    {
        SftpSource spellings;
        spellings.id = SourceStore::newId(); spellings.name = "spellings"; spellings.host = "198.51.100.12"; spellings.port = 22;
        const auto originalSources = SourceStore::loadSources();
        SourceStore::saveSources(originalSources + QVector<SftpSource>{spellings});
        const QVector<LocalTrack> rows{
            track("/m/1.mp3", "Thunder", "AC/DC", "Back in Black", "", 1), track("/m/2.mp3", "Hells Bells", "AC/DC", "Back in Black", "", 2),
            track("/n/1.mp3", "Rock Song", "ACDC", "Live", "AC DC", 1), track("/o/1.mp3", "Another", "AC-DC", "Other", "", 1),
            track("/p/1.mp3", "Never Gonna", "Aaliyah - Topic", "Single", "", 1), track("/p/2.mp3", "Try Again", "Aaliyah", "Single", "", 2),
            track("/q/1.mp3", "Collab", "5Lan Feat Handy", "Collab", "", 1), track("/q/2.mp3", "Solo", "5Lan", "Solo", "", 1),
            track("/r/1.mp3", "Jam", "Little Feat & Friends", "Jam", "", 1)};
        {
            TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
            CHECK(cache.isOpen() && cache.store(spellings.id, rows));
        }
        Library lists;
        for (const char *needle : {"acdc", "ac dc", "AC/DC", "ac-dc"}) {
            const QVariantList found = lists.artists(needle);
            CHECK(found.size() == 1);
            const QVariantMap row = found.first().toMap();
            CHECK(row.value("label").toString() == "AC/DC" && row.value("tracks").toInt() == 4 && row.value("albums").toInt() == 3);
            const QStringList expectedPaths{"/m/1.mp3", "/m/2.mp3", "/n/1.mp3", "/o/1.mp3"};
            QStringList all = paths(lists.artistItems(row.value("name").toString()));
            all.sort();
            CHECK(all == expectedPaths);
            CHECK(lists.albums(row.value("name").toString()).size() == 3);
            CHECK(lists.allAlbums(needle).size() == 3);
        }
        // Multi-select adds the items of each picked artist, one list after the other.
        const double picked = lists.createPlaylist("Picked artists");
        CHECK(picked > 0);
        CHECK(lists.addToPlaylist(picked, lists.artistItems("AC DC")));
        CHECK(lists.addToPlaylist(picked, lists.artistItems("aaliyah - topic")));
        QStringList entries = paths(lists.playlistEntries(picked));
        entries.sort();
        CHECK(entries == (QStringList{"/m/1.mp3", "/m/2.mp3", "/n/1.mp3", "/o/1.mp3", "/p/1.mp3", "/p/2.mp3"}));
        CHECK(lists.artists("aaliyah").size() == 1 && lists.artists("aaliyah").first().toMap().value("label").toString() == "Aaliyah");
        CHECK(lists.artists("5lan").size() == 1 && lists.artists("5lan").first().toMap().value("label").toString() == "5Lan");
        CHECK(lists.artists("little feat").size() == 1 && lists.artists("little feat").first().toMap().value("label").toString() == "Little Feat & Friends");
        TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
        CHECK(cache.removeSource(spellings.id));
        SourceStore::saveSources(originalSources);
    }
    // Position-only saves are a small overlay on the saved queue; a full save wins again.
    {
        Library queues;
        QVariantList items;
        for (const char *name : {"a.mp3", "b.mp3", "c.mp3"}) items.append(QVariantMap{{"source", ""}, {"path", name}});
        queues.saveQueue(items, 0, 0, false, 0);
        queues.saveQueuePosition(3, 2, 12345, true, 1);
        QVariantMap loaded = queues.loadQueue();
        CHECK(loaded.value("index").toInt() == 2 && loaded.value("position").toLongLong() == 12345);
        CHECK(loaded.value("shuffle").toBool() && loaded.value("repeat").toInt() == 1 && loaded.value("items").toList().size() == 3);
        queues.saveQueuePosition(7, 1, 99, false, 2); // belongs to a different list: ignored, the full file stands
        loaded = queues.loadQueue();
        CHECK(loaded.value("index").toInt() == 0 && loaded.value("position").toLongLong() == 0);
        queues.saveQueue(items, 1, 500, false, 0);
        loaded = queues.loadQueue();
        CHECK(loaded.value("index").toInt() == 1 && loaded.value("position").toLongLong() == 500 && !loaded.value("shuffle").toBool());
        CHECK(queues.allItems().size() == queues.trackCount());
    }
    // Removing a server forgets its pinned host key, unless another server still uses that host and port.
    {
        SftpSource a, b, c;
        a.id = SourceStore::newId(); a.host = "pin.example"; a.port = 22; a.name = "a";
        b.id = SourceStore::newId(); b.host = "PIN.example"; b.port = 22; b.name = "b";
        c.id = SourceStore::newId(); c.host = "pin.example"; c.port = 2200; c.name = "c";
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{a, b, c});
        Library withPins;
        for (int i = 0; i < 100 && withPins.scanning(); ++i) { // removal is refused during a scan
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        CHECK(!withPins.scanning());
        SourceStore::trustFingerprint("pin.example", 22, "SHA256:aaa");
        SourceStore::trustFingerprint("pin.example", 2200, "SHA256:ccc");
        CHECK(withPins.trustedHostKey("pin.example", 22) == "SHA256:aaa");
        withPins.removeSftpSource(a.id);
        CHECK(withPins.trustedHostKey("pin.example", 22) == "SHA256:aaa"); // b still uses it
        withPins.removeSftpSource(b.id);
        CHECK(withPins.trustedHostKey("pin.example", 22).isEmpty());
        CHECK(withPins.trustedHostKey("pin.example", 2200) == "SHA256:ccc");
        withPins.replaceTrustedHost("pin.example", 2200, "SHA256:new");
        CHECK(withPins.trustedHostKey("pin.example", 2200) == "SHA256:new");
        withPins.replaceTrustedHost("pin.example", 2200, "bogus"); // not a fingerprint: ignored
        CHECK(withPins.trustedHostKey("pin.example", 2200) == "SHA256:new");
    }
    // A removal confirmed during a scan is applied when the scan ends, not dropped.
    {
        SftpSource d;
        d.id = SourceStore::newId(); d.name = "pending";
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{d});
        Library busy;
        auto sourceCount = [&] { return busy.sftpSources().size(); };
        auto settle = [&] {
            for (int i = 0; i < 200 && busy.scanning(); ++i) {
                QEventLoop wait;
                QTimer::singleShot(50, &wait, &QEventLoop::quit);
                wait.exec();
            }
        };
        settle();
        const int before = sourceCount();
        busy.rescan();
        CHECK(busy.scanning());
        busy.removeSftpSource(d.id);
        CHECK(sourceCount() == before); // still listed while the scan runs
        settle();
        for (int i = 0; i < 20 && sourceCount() == before; ++i) {
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        CHECK(sourceCount() == before - 1);
    }
    // Switching a server from a key to a password removes the stored private key.
    {
        SftpSource k;
        k.id = SourceStore::newId(); k.name = "keyed"; k.host = "key.invalid"; k.port = 22; k.user = "u"; k.root = "/m"; k.useKey = true;
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{k});
        {
            QFile key(SourceStore::keyFilePath(k.id));
            CHECK(key.open(QIODevice::WriteOnly));
            key.write("not a real key");
        }
        Library keys;
        for (int i = 0; i < 100 && keys.scanning(); ++i) {
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        CHECK(SourceStore::hasKey(k.id));
        QVariantMap fields{{"id", k.id}, {"name", "keyed"}, {"host", "key.invalid"}, {"port", 22}, {"user", "u"}, {"root", "/m"},
                           {"useKey", true}, {"scanMode", 1}, {"password", ""}, {"passphrase", ""}};
        CHECK(keys.saveSftpSource(fields).isEmpty() && SourceStore::hasKey(k.id)); // still a key login
        for (int i = 0; i < 100 && keys.scanning(); ++i) {
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        fields["useKey"] = false;
        fields["password"] = "secret";
        CHECK(keys.saveSftpSource(fields).isEmpty());
        CHECK(!SourceStore::hasKey(k.id));
    }
    // Alternative address: stored with the source, validated, pinned and unpinned with the server, and never part of the
    // identity of its tracks.
    {
        SftpSource a, other;
        a.id = SourceStore::newId(); a.name = "alt"; a.host = "main.invalid"; a.port = 22; a.user = "u"; a.root = "/m";
        a.altHost = "vpn.invalid"; a.altPort = 2200;
        other.id = SourceStore::newId(); other.name = "other"; other.host = "vpn.invalid"; other.port = 2200; other.user = "u"; other.root = "/m";
        const LocalTrack song = track("/m/song.mp3", "Song", "Artist", "Album", "", 1);
        {
            TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
            CHECK(cache.store(a.id, {song}));
        }
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{a});
        Library withAlt;
        const auto settle = [&] {
            for (int i = 0; i < 100 && withAlt.scanning(); ++i) {
                QEventLoop wait;
                QTimer::singleShot(50, &wait, &QEventLoop::quit);
                wait.exec();
            }
        };
        settle();
        CHECK(withAlt.isAvailable(a.id, song.path));
        CHECK(withAlt.sourceDraft(a.id).value("alternative").toString() == "vpn.invalid:2200");
        const QString albumKey = withAlt.infoFor(a.id, song.path).value("albumKey").toString();
        // The source line says so when the alternative address is the one in use.
        CHECK(!withAlt.infoFor(a.id, song.path).value("source").toString().contains("Alternative address"));
        SourceConnect::AddressPreference::shared().worked(a.id, SourceConnect::Alternative);
        CHECK(withAlt.infoFor(a.id, song.path).value("source").toString().endsWith("alt · Alternative address"));
        SourceConnect::AddressPreference::shared().worked(a.id, SourceConnect::Main);
        CHECK(!withAlt.infoFor(a.id, song.path).value("source").toString().contains("Alternative address"));

        // Pins of the main and the alternative address; a server that uses the alternative host as its main address keeps it.
        SourceStore::trustFingerprint("main.invalid", 22, "SHA256:key");
        SourceStore::trustFingerprint("vpn.invalid", 2200, "SHA256:key");
        QVariantMap fields{{"id", a.id}, {"name", "alt"}, {"host", "main.invalid"}, {"port", 22}, {"user", "u"}, {"root", "/m"},
                           {"useKey", false}, {"scanMode", 1}, {"password", ""}, {"passphrase", ""}, {"alternative", "vpn.invalid:2200"}};
        // Bad input is refused; the same address as the main one is no alternative.
        {
            const QVariantMap good = fields;
            for (const char *bad : {"user@server", "host name", "host#x", "host?x", "[::1]"}) {
                fields["host"] = bad;
                CHECK(!withAlt.saveSftpSource(fields).isEmpty());
            }
            fields = good;
        }
        fields["alternative"] = "bad address";
        CHECK(!withAlt.saveSftpSource(fields).isEmpty());
        fields["alternative"] = "vpn.invalid:99999";
        CHECK(!withAlt.saveSftpSource(fields).isEmpty());
        fields["alternative"] = "MAIN.invalid:22";
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        CHECK(withAlt.sourceDraft(a.id).value("alternative").toString().isEmpty());
        CHECK(withAlt.trustedHostKey("vpn.invalid", 2200).isEmpty()); // nobody uses it any more
        settle();
        // Changing the address changes neither the source id nor what the library holds for it.
        fields["alternative"] = "198.51.100.2"; // no port: the main port
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        settle();
        CHECK(withAlt.sourceDraft(a.id).value("alternative").toString() == "198.51.100.2");
        CHECK(withAlt.isAvailable(a.id, song.path) && withAlt.trackCount() >= 1);
        CHECK(withAlt.infoFor(a.id, song.path).value("albumKey").toString() == albumKey);
        // Changing only the case of the main host keeps its pin; a different main host forgets the old pin.
        for (int i = 0; i < 1200 && withAlt.scanning(); ++i) { // the scan of the unreachable address has to give up first
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        fields["alternative"] = "";
        fields["host"] = "MAIN.invalid";
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        settle();
        CHECK(withAlt.trustedHostKey("main.invalid", 22) == "SHA256:key");
        fields["host"] = "new.invalid";
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        settle();
        CHECK(withAlt.trustedHostKey("main.invalid", 22).isEmpty());
        fields["host"] = "main.invalid";
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        settle();
        fields["alternative"] = "198.51.100.2";
        CHECK(withAlt.saveSftpSource(fields).isEmpty());
        settle();
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{other});
        Library second;
        for (int i = 0; i < 100 && second.scanning(); ++i) {
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        fields["alternative"] = "vpn.invalid:2200";
        CHECK(second.saveSftpSource(fields).isEmpty());
        for (int i = 0; i < 100 && second.scanning(); ++i) {
            QEventLoop wait;
            QTimer::singleShot(50, &wait, &QEventLoop::quit);
            wait.exec();
        }
        SourceStore::trustFingerprint("vpn.invalid", 2200, "SHA256:key");
        second.removeSftpSource(a.id); // main.invalid is free; vpn.invalid:2200 is still the main address of "other"
        CHECK(second.trustedHostKey("main.invalid", 22).isEmpty());
        CHECK(second.trustedHostKey("vpn.invalid", 2200) == "SHA256:key");
        second.removeSftpSource(other.id);
        CHECK(second.trustedHostKey("vpn.invalid", 2200).isEmpty());
    }
    // Saving a source reads only that source. A new login or name reads nothing; an edit that changes what is found
    // (here the host) reads that one source, not the local folders and not the other servers. The tracks of everything
    // that was not read stay in the library.
    {
        SftpSource a, b, empty;
        a.id = SourceStore::newId(); a.name = "scan-a"; a.host = "scan-a.invalid"; a.port = 22; a.user = "u"; a.root = "/m";
        b.id = SourceStore::newId(); b.name = "scan-b"; b.host = "scan-b.invalid"; b.port = 22; b.user = "u"; b.root = "/m";
        empty.id = SourceStore::newId(); empty.name = "scan-empty"; empty.host = "scan-empty.invalid"; empty.port = 22; empty.user = "u"; empty.root = "/m";
        const LocalTrack songA = track("/m/a.mp3", "Song A", "Artist A", "Album A", "", 1);
        const LocalTrack songB = track("/m/b.mp3", "Song B", "Artist B", "Album B", "", 1);
        {
            TrackCache cache(SourceStore::dataDirectory() + "/library.sqlite");
            CHECK(cache.store(a.id, {songA}));
            CHECK(cache.store(b.id, {songB}));
        }
        SourceStore::saveSources(SourceStore::loadSources() + QVector<SftpSource>{a, b, empty});
        QFile localFile(music + "/Single source scan.wav");
        CHECK(localFile.open(QIODevice::WriteOnly));
        localFile.close();
        Library one;
        const auto settle = [&] {
            for (int i = 0; i < 1200 && one.scanning(); ++i) {
                QEventLoop wait;
                QTimer::singleShot(50, &wait, &QEventLoop::quit);
                wait.exec();
            }
            CHECK(!one.scanning());
            return 0;
        };
        const auto status = [&](const QString &id) {
            for (const QVariant &entry : one.sftpSources()) {
                if (entry.toMap().value("id").toString() == id) return entry.toMap();
            }
            return QVariantMap();
        };
        settle();
        CHECK(one.isAvailable(QString(), localFile.fileName()));
        QVariantMap fields{{"id", a.id}, {"name", "scan-a"}, {"host", "scan-a.invalid"}, {"port", 22}, {"user", "u"}, {"root", "/m"},
                           {"useKey", false}, {"scanMode", 0}, {"password", ""}, {"passphrase", ""}};
        // The local file is gone from the disk: only a scan of the local folders would notice.
        CHECK(QFile::remove(localFile.fileName()));
        const int tracksBefore = one.trackCount();
        // A new password and a new name: no scan at all.
        fields["password"] = "new password";
        fields["name"] = "scan-a renamed";
        CHECK(one.saveSftpSource(fields).isEmpty());
        CHECK(!one.scanning());
        CHECK(status(a.id).value("name").toString() == "scan-a renamed" && SourceStore::readSecret(a.id, "password") == "new password");
        CHECK(status(a.id).value("error").toString().isEmpty() && status(b.id).value("error").toString().isEmpty());
        // The scan mode changes how tags are read: this source is scanned, the other one and the local folders are not.
        fields["scanMode"] = 1;
        CHECK(one.saveSftpSource(fields).isEmpty());
        CHECK(one.scanning());
        CHECK(status(a.id).value("scanning").toBool() && !status(b.id).value("scanning").toBool());
        settle();
        CHECK(!status(a.id).value("error").toString().isEmpty()); // scan-a.invalid cannot be reached
        CHECK(status(b.id).value("error").toString().isEmpty() && !status(b.id).value("scanning").toBool());
        CHECK(one.isAvailable(QString(), localFile.fileName())); // not read again
        CHECK(one.isAvailable(a.id, songA.path) && one.isAvailable(b.id, songB.path) && one.trackCount() == tracksBefore);
        // A source that is switched off is not contacted, whatever is edited.
        one.setSourceEnabled(b.id, false);
        settle();
        fields["id"] = b.id; fields["name"] = "scan-b"; fields["host"] = "scan-b-moved.invalid";
        CHECK(one.saveSftpSource(fields).isEmpty());
        CHECK(!one.scanning() && status(b.id).value("error").toString().isEmpty());
        // A source with nothing in the library yet is read even for a new password, so the fixed login shows its tracks.
        fields["id"] = empty.id; fields["name"] = "scan-empty"; fields["host"] = "scan-empty.invalid"; fields["scanMode"] = 0;
        fields["password"] = "typo fixed";
        CHECK(one.saveSftpSource(fields).isEmpty());
        CHECK(one.scanning() && status(empty.id).value("scanning").toBool() && !status(a.id).value("scanning").toBool());
        settle();
        CHECK(!status(empty.id).value("error").toString().isEmpty());
        // A new source is scanned alone.
        SftpSource added;
        added.id = SourceStore::newId();
        fields["id"] = added.id; fields["name"] = "scan-new"; fields["host"] = "scan-new.invalid";
        CHECK(one.saveSftpSource(fields).isEmpty());
        CHECK(one.scanning() && status(added.id).value("scanning").toBool() && !status(empty.id).value("scanning").toBool());
        settle();
        CHECK(!status(added.id).value("error").toString().isEmpty());
        CHECK(one.isAvailable(QString(), localFile.fileName()) && one.isAvailable(a.id, songA.path));
    }
    std::puts("tst_library: all checks passed");
    return 0;
}
