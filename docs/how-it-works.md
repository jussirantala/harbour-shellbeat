---
title: How it works
layout: default
---

# How it works

This page describes the design as of version 0.5.10.

Shellbeat is a C++/QML (Qt 5.6, Silica) application. It has four moving parts:
Sources, Scanner, Library and Playback, behind a thin UI.

```
  Sources -----------------------------------------------------------
    local folders / SD card, remote files over SFTP (libssh2)
    one SSH session per worker thread
       |
       v
  Scanner -----------------------------------------------------------
    walk the tree, skip unchanged by size + mtime,
    read tags (ffprobe on the server, or partial SFTP reads), cache covers
       |
       v
  Library -----------------------------------------------------------
    SQLite cache, Qt lists for artists / albums / tracks
    rescans index results in the background before replacing the browsable library
       |
       +--> UI        Silica pages: browse, filter, search, cover art
       +--> Playback  local file directly, or SFTP streamed through a
                     127.0.0.1 HTTP server (HTTP Range -> SFTP read)
```

The Library is the hub: the Scanner fills it, the UI reads it, and Playback
asks it for the file to play.

## Sources

Two kinds of sources provide files:

- **LocalSource** - plain directories: the Music folder in the app's home and the
  SD card.
- **SftpSource** - a remote tree over SFTP, using the bundled **libssh2**.

Directory walking and tag reading happen on worker threads. Each worker thread
keeps **one SSH session** of its own: libssh2 sessions are not safe to share
across threads, and one session per thread avoids opening a new connection per
file. Local folders are scanned in the background while servers are scanned one
after another, not in parallel.

## Scanner

The Scanner walks the source tree and turns files into library entries.

- Files are **skipped when unchanged**, decided from size and modification time, for local files and for
  servers alike, so rescans are cheap and the library stays correct between launches. The app starts from the
  cached index at once and scans only the local folders in the background; a server is listed again when you
  rescan. Saving a server scans only that server (a new one, or one whose address, port, alternative address,
  user, music folder or scan mode changed); the local folders and other servers keep their cached rows, which
  stay in the library. Saving only a new name or login (password, passphrase, key) does not scan: connections
  read the saved login each time, and the cover session and the remembered address are dropped so the next
  connection uses the new one.
- **Server-side scan:** if `ffprobe` is found on the server (in `PATH`, `~/.local/bin` or `~/bin`),
  it runs over SSH and only metadata records come back. Finished records are kept if a scan breaks.
- **SFTP fallback:** without `ffprobe`, Shellbeat reads the head and tail of each file with partial
  SFTP reads and parses ID3, Vorbis comments and MP4 atoms itself. Files are never downloaded whole.
- Cover art is fetched on demand from folder images (`cover.jpg`, `folder.jpg`, `front.jpg`), falling
  back to embedded art, then optionally MusicBrainz / Cover Art Archive. Successful results are cached locally; a rescan retries missing covers.
  Online requests run on a thread of their own with a timeout (about 15 seconds per album), and misses are remembered
  (a week when the services have no cover, an hour after a network failure).

## Library

The library is stored in **SQLite**, and exposed to QML through
Qt list models for artists, albums and tracks. Browsing, filtering and search run
against that cache rather than against the file tree, so it stays responsive even
with a large remote collection.
Album views show the most common tagged year when there is a clear choice. Album identity uses the
normalized title, album artist (falling back to track artist) and source: the same title and credit
make one album whatever the folder, unless both sides have a known year and the years differ, or both
have a MusicBrainz release id and the ids differ. A folder without a year joins the first album it fits.
Albums without a title or credit are never merged across folders; numbered `CD`, `Disc` and `Disk`
subfolders of a tagged release are one folder. An album's cover is looked up across all its
folders (cover files in any folder, then a picture embedded in one of its first tracks, then the optional online lookup) and cached once per album. Artist views link to complete albums while keeping track performer credits.
Compilations with different track artists need a consistent album artist tag to group together.

Artists and albums are grouped without regard to case: "ABBA", "Abba" and " abba " are one artist, and the same goes for album titles. Extra spaces, invisible characters, full-width and other compatibility forms (for example `ＡＢＢＡ`) and typographic quotes, dashes and ellipses are treated as their plain forms for grouping and search. Accents do not make names different either ("Motörhead" and "Motorhead", "Hääyö" and "Haayo" are one artist; ø, æ, œ, ß, ł, đ and þ count as o, ae, oe, ss, l, d and th), so a search for `motorhead` finds Motörhead; this also merges Finnish ä/a and ö/o, and letters of other scripts keep their marks (Cyrillic й, Japanese voiced kana).  A standalone "and" and " & " are the same word ("Simon & Garfunkel" and "Simon and Garfunkel"; "Band" and `AC&DC` are unaffected, and "+", "n'" and "ja" are not treated this way); names are never split at commas, "&" or "and", so "Earth, Wind & Fire" stays one artist. Punctuation and spacing do not make names different either: after the case, accent and "&"/"and" handling above, everything that is not a letter or a number (of any script, with the combining marks that belong to a letter) is ignored, spaces included, so `AC/DC`, `AC-DC`, `AC DC` and `ACDC` are one artist, "1200 Mic's" and "1200 Mics" are one, "Guns N' Roses" and "Guns N Roses" are one, and "Simon & Garfunkel" still equals "Simon and Garfunkel" (the "&" is dropped like any other symbol once the two spellings have been made the same). A name made only of symbols (`!!!`, `÷`) keeps its characters instead, so such names stay apart from each other and from every other name. Album titles are matched with the same key as artists, so titles that differ only in case, accents, punctuation and spacing are the same title (releases are still told apart by album artist and folder; titles that differ in any letter or number stay separate). Search matches the same way: `acdc` and `ac dc` both find AC/DC. A featured artist is not part of the artist: "Daft Punk feat. Romanthony", "Daft Punk ft. X", "Daft Punk (featuring X)" and "Daft Punk [feat. X]" are filed under "Daft Punk" (`feat.`, `ft.` and `featuring`, and the plain words `feat` and `ft` without a dot when a name follows them, as in "5Lan Feat Handy"; `(feat X)` and `[ft X]` can omit the dot; any case, also for the album artist). A trailing `feat` or `ft` with nothing after it never splits, and neither do band names that contain the word: a built-in list (only "Little Feat" so far) and a data rule, which does not split "X Feat Y" when the library has an artist credited just "X Feat" ("Little Feat & Friends" stays whole whenever "Little Feat" is in the library, and so does "Artist Feat Y" next to "Artist Feat"). The library collects those "X Feat" names first, in the same background step that builds the index, and then splits, while the track still shows its full credit and search still finds the guest. When the tags carry MusicBrainz ids (`MusicBrainz Artist Id`, `MusicBrainz Album Artist Id` and `MusicBrainz Album Id`, as written by Picard; read from ID3, FLAC/Ogg/Opus, MP4/M4A and from `ffprobe` on servers), the ids decide: the same artist id is one artist whatever the spelling ("The Beatles" and "Beatles, The"), two artists that share a name but not an id stay apart, and the same release id is one album across folders and spellings (but not across sources). A credit with several ids ("A & B" as two artists) is grouped by its name instead. A track without ids joins the artist of its name when the library knows exactly one id for that name. After an update the files are read once more for the ids: local files in the background scan, server files on the next normal server scan (starting Shellbeat never starts a server scan). When one tag holds several separate values, each is an artist and the track is listed under all of them: ID3v2.4 `TPE1`/`TPE2` with several NUL-separated values, and repeated `ARTIST`/`ALBUMARTIST` comments in FLAC, Ogg and Opus. The album belongs to the first album artist, or to the first artist when there is none, and the track shows its names joined with a comma. A single name is never split: `;`, `/`, `&`, `and` and commas inside one value, and any ID3v2.3 text, stay as they are (`AC/DC`, `Earth, Wind & Fire`). The same goes for files probed with `ffprobe` on a server, which hands over repeated tags joined with `;`, indistinguishable from a name that contains one; a multi-valued file is split only when it is read by Shellbeat itself (local folders and the SFTP-only scan). A trailing " - Topic" (any case, any dash with spaces around it) is dropped from artist and album-artist names, both for grouping and for the label shown, so "Aaliyah - Topic" is "Aaliyah" (YouTube Music tags artists that way); a name that is only "Topic" stays as it is. A leading "The" still makes names different. The tags in the files and the cache are never changed; the list shows the spelling with the most capital letters, then the most tracks, then the most punctuation and apostrophes, then the most accented letters, then the lexically smallest ("Motörhead" beats "Motorhead", `AC/DC` beats `ACDC` and "Guns N' Roses" beats "Guns N Roses" when the track counts tie).
The duplicate filter hides copies in different folders of one album, but keeps tracks on identically titled
releases with distinct credits, known different years or different release ids; copies at the same path on
different sources can still be deduplicated. Copies whose length is unknown on both sides match when their file
sizes are within 5 %.
Older remote cache rows remain available offline and are refreshed on the next successful scan.

From a row’s **Add to playlist…** menu, an album contributes all its visible tracks and an artist
contributes only tracks credited to that performer, in album and track order. This respects disabled
sources and the library’s duplicate filter. **Select multiple** in the list’s pull-down menu lets you
choose several rows, then add to a playlist or cancel. Tracks are added in visible row order, with
overlapping track references included once per operation. Changing the list or filter clears the
selection. Adding the same track again in another operation creates another playlist entry.

## Playback

If a file cannot play, Shellbeat shows “Can’t play this file” and skips forward without repeating or wrapping the queue. Standalone M4A media segments need their initialization data.

- A source that is switched off on the Sources page is skipped everywhere: no scan, connection, ffprobe,
  cover or lyrics lookup. Its queue and playlist entries stay stored but are hidden (a playlist whose entries all
  come from switched-off sources is hidden too; empty playlists stay) and return in their places when the source is
  switched on. A current queue entry from a switched-off source moves to the next available entry (nothing starts
  playing), or the player shows no track. The track that is playing when its source is switched off plays to the end
  and is hidden once it stops. Entries that are unavailable for another reason (a missing file, an unreachable server)
  are shown greyed out and skipped.
- **Local files** are handed to the player directly. Duplicate copies of a track are hidden by default
  (local first, then lossless, bitrate, sample rate).
- **SFTP files** are played through a small HTTP server inside the app that
  listens only on **127.0.0.1** and answers **HTTP Range requests**. QtMultimedia
  plays that URL, and because it can seek with Range requests, seeking works for
  **FLAC, MP3, AAC/M4A, Ogg Vorbis and Opus**.
- **Read-ahead:** a background download fetches the playing track completely over one
  SSH/SFTP session into a private file in the app's cache directory (`.../stream/`,
  capped at 500 MB, deleted when the track changes or the app exits). The server
  answers Range requests from that growing file and waits for bytes that have not
  arrived yet. A seek beyond the downloaded part moves the download to that offset
  and the gap is filled afterwards. The `moov` check for M4A runs on the first
  connection. Files over the cap, or without enough free space, are read
  directly from the server as before. No mutex is held while the network is used.
- **Audio output recovery:** when the audio output disappears (for example a Bluetooth headset reconnects), the
  pipeline keeps "playing" without sound. If the position stands still for five seconds, or the audio backend
  reports a resource error, the player is rebuilt at the same position, up to three times in a row; a paused
  track stays paused.
- **Buffering:** when the player has been waiting for data, the app pauses it, shows
  "Buffering… N %" (Now playing, mini player, cover) and resumes once about ten
  seconds of audio (estimated from the bitrate) are buffered. MPRIS keeps reporting Playing.

- **Data saver** runs `ffmpeg -ss <start> -i <quoted path> -c:a libopus -b:a <kbps> -f ogg -` on the server over
  an SSH exec channel (the file name is single-quoted for the remote shell) and relays stdout through the same
  loopback server as `audio/ogg`. The stream cannot seek, so a seek restarts it at the new time and the app adds
  that offset to the displayed position. The encoder output is written to the same kind of cache file and ffmpeg runs
  ahead of the player. Nothing is written on the server (no temporary files, cache, logs or pid files); the remote process keeps running until the next track starts or playback is stopped, then the channel closes.
  The target is 64, 96, 128, 256 or 320 kbps. A track whose known bitrate is at most 110 % of the target plays as the original, so it is not re-encoded. The limits are 70.4, 105.6, 140.8, 281.6 and 352 kbps for the five targets; a 320 kbps MP3 plays as the original at 320 kbps but is re-encoded at 256 kbps and below.

## Queue, playlists and lyrics

- The queue stores track references (source and path), the current index,
  position, shuffle and repeat, and is restored paused after a restart.
- Shuffle keeps the playing track first and shuffles the rest; each item
  remembers its original position so turning shuffle off restores the order.
  Repeat cycles off, all, one. Repeat one starts the current track again at its natural end; a manual
  **Next** still moves on if there is another playable track.
- Playlists live in the library SQLite cache database; they can be exported to
  `~/Documents/Shellbeat/*.m3u8`.
- Lyrics are read from embedded tags, then `.lrc`/`.txt` beside the file, and
  only if you enable it from LRCLIB. Now playing labels the source, centres short plain lyrics
  or follows the current synced line in the middle of the artwork area. Online cover, lyrics and tab features are
  off by default; no music files or credentials are ever sent.

## UI

The interface is built with Silica QML pages: artist, album and track browsing,
search, cover art, Now playing (cover or lyrics), queue, playlists and settings.
Album headers and thumbnails share the same artwork and use a dimmed note while artwork loads or when none is available.
Now playing reserves the same space for cover art and lyrics, using more of tall displays and scrolling on short ones.
Lock screen and media key
controls use MPRIS (`Amber.Mpris`): the app publishes title, artist, album, duration, position and a cached cover
file, and handles play, pause, next, previous, stop and seek requests. Repeat and shuffle are shared
with MPRIS clients: changes from either the app or a client update the same queue settings. The Sailfish
home-screen cover offers play/pause and next for the current track (small covers may show only
play/pause), or shuffle all when no track is selected and the library contains music.

## Next

Start at [Server setup](../server-setup/) to connect to your own machine, or read
[Security and privacy](../security-privacy/) for how credentials and network access
are handled.

## Saving original tracks and MP3 downloads

Download uses a background worker independent of playback. It copies a local file or opens a separate authenticated,
read-only SFTP session; the original download does not use ffmpeg or reuse the playback cache. Shellbeat writes to a hidden temporary file in
the chosen folder and publishes the final filename only after a complete transfer, without replacing existing files.
If the folder does not support atomic publication without replacement, the download fails rather than falling back to an
unsafe copy. An abrupt app or device shutdown can leave a hidden temporary file, but not a partial file with the final name.

**Download as MP3** is offered for SFTP tracks that are not MP3 already. When the download page opens, Shellbeat
asks the server once per session (over an SSH exec channel, like Data saver) whether `ffmpeg` exists and lists the
`libmp3lame` encoder; the Format selector appears only if it does. The worker then runs
`ffmpeg -nostdin -v error -i <quoted path> -map 0:a:0 -map 0:v:0? -c:v copy -disposition:v:0 attached_pic -map_metadata 0 -map_metadata 0:s:a:0
-c:a libmp3lame -b:a <kbps>k -id3v2_version 3 -write_xing 0 -f mp3 -` on the server (the path is single-quoted for the
remote shell, a path that starts with `-` gets a `./` prefix) and writes stdout into the same kind of hidden temporary
file. The bitrate is the smallest standard MP3 CBR rate (32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256,
320 kbps) that is at least the original's known bitrate, at most 320; an unknown bitrate gives 320. The Xing header
is skipped because standard output cannot be rewound. For the same reason ffmpeg leaves the size in the ID3 header at 0;
before publishing, Shellbeat walks the tag's frames in the temporary file and writes the real size into the 4 header
bytes (only when the tag ends at padding or an MPEG frame, otherwise the file is kept as ffmpeg wrote it). Tags of Ogg
Opus and Vorbis files, which are stored per stream, are read from the audio stream as well. The file is published as the original base name plus `.mp3`
only when ffmpeg exits with status 0 and wrote output; if ffmpeg fails before writing anything (for example a cover
format MP3 cannot hold), it is run once more without the cover. Cancel, a lost connection, a failed conversion or a
full disk discard the temporary file, and closing the SSH channel ends the remote ffmpeg. An MP3 original has no MP3 option.
