# Shellbeat

A music player for Sailfish OS that plays your music straight from an SSH/SFTP server, as well as
from local folders and the SD card.

Shellbeat scans the tags of your files and builds one library of artists and albums that you can
browse, filter and search. No server software is needed: just music files on a machine you can reach
over SSH. The current release is **0.5.9**. It is built for the Jolla Store (Harbour rules,
Sailjail sandbox) but is not in the store yet.

There is also a desktop version for macOS and Windows:
[Shellbeat for desktop](https://jussirantala.github.io/shellbeat-desktop/)
([source](https://github.com/jussirantala/shellbeat-desktop)).

<p align="center"><img src="docs/screenshots/now-playing.png" width="270" alt="Now playing"></p>

## Features

### Sources and scanning

- Local folders (the home Music folder, the SD card) and SFTP servers, all merged into one library.
- Login with a private key (optional passphrase) or with a user name and password. Keys are imported
  from Documents or Downloads and copied into the app's private storage.
- **Host key pinning:** the first connection shows the server's host key fingerprint and only
  connects after you accept it. Later connections must present the same key; a changed key stops the
  connection. Changing a server's main address or port forgets the old address's pinned key when no other
  server uses it.
- **Alternative address:** an optional second address for a server (for example its VPN address) that is
  used when the main one can't be reached, only with the same host key as the main address. Shellbeat
  does not save a separate pin for the alternative and warns if the main address presented a changed key.
- **Server-side scan:** when `ffprobe` is available on the server (also found in `~/.local/bin` and
  `~/bin`), tags are read there and only metadata travels over the network. Without it, Shellbeat falls
  back to SFTP and reads tags from parts of each file. Unchanged files are skipped on rescans. The previous
  library stays available while scan results are indexed. Startup refreshes local metadata only;
  older server tags are reread during the next normal server scan.
- **Saving a server scans only that server:** a new server, or a changed address, port, alternative address,
  user name, music folder or scan mode, reads just that server again; other servers and the local folders
  are not touched. Changing only the name, password, passphrase or key does not scan at all: the next
  connection uses the new login. (A server that has no tracks in the library yet is read after any save.)
  The status line of a server that failed with the old login keeps showing the error until the next scan,
  e.g. **Scan all sources** in the Sources menu. **Test connection** uses the password or passphrase typed in
  the field, or the saved one when the field is empty, and says which.
- **Per-source switch:** every folder and server on the Sources page has an on/off switch (on by
  default, kept across restarts and upgrades). A source that is off disappears from the library, search,
  counts and the app cover, and is never scanned or connected to (no ffprobe, cover or lyrics lookups).
  Its cached index is kept, so switching it on again is instant, with no rescan. Its queue and playlist
  entries stay stored but are hidden (queue and playlist counts only count the entries shown), and they come
  back in their places when the source is switched on again. A playlist whose entries all come from sources
  that are off is hidden too (also from Add to playlist), and an empty playlist is always shown. If the current
  queue entry is from a source that is off, the player moves to the next available entry without starting it,
  or shows the empty player when there is none; the lock screen and headset buttons follow. Exporting a
  playlist as M3U8 writes all its entries. The duplicate filter only looks at sources that are on. If you switch off the source
  of the playing track, that track keeps playing and is skipped afterwards; seeking inside a Data saver
  stream of it is not possible once the source is off.
- Tags are read from ID3 (MP3), Vorbis comments (FLAC, Ogg, Opus) and MP4 atoms (M4A/AAC);
  the library also scans WAV files.

### Playback

- Streaming playback with seeking for FLAC, MP3, AAC/M4A, Ogg Vorbis and Opus. SFTP tracks are
  played through a loopback-only (127.0.0.1) HTTP range server inside the app.
- **Read-ahead for weak connections** (always on): while an SFTP track plays, Shellbeat downloads the
  whole file as fast as the link allows over one SSH session into a temporary file in the app's private
  cache (`~/.cache/io.github.jussirantala/harbour-shellbeat/stream`) and plays from that file, so a slow or
  unstable link no longer interrupts the music as long as the download keeps ahead. A seek ahead of the
  downloaded part moves the download there and fills the gap afterwards. The file is deleted when the
  track changes and when the app exits (leftovers are removed at startup; the cache is capped at 500 MB).
  If the player runs out of data, Shellbeat pauses and shows “Buffering… N %” (Now playing, mini player
  and app cover) until about 10 seconds of audio are buffered, then resumes; media controls keep
  reporting Playing. Files larger than 500 MB or when the phone is short of space are streamed directly as before.
- **Audio output recovery**: if the audio output disappears (for example a Bluetooth headset that disconnects and
  reconnects) and the position stands still for five seconds, or the audio backend reports a resource error, the
  player is rebuilt at the same position, up to three times in a row. A paused track stays paused.
- **M4A must be a complete file** with a `moov` box. Standalone fragmented-MP4 media segments (for
  example HLS audio segments without initialization data) cannot play. Shellbeat shows
  “Can’t play this file” and skips forward without repeating or wrapping the queue.
  For local fragmented M4A with a complete segment index, Shellbeat uses the full indexed duration
  rather than the media backend’s first-segment estimate.
- **Queue** that survives restarts. Drag the handle on a row to reorder, or use **Move up** / **Move down**
  in its context menu. **Remove** shows an undo countdown.
- **Shuffle** (the current track keeps playing; turning it off restores the order) and **repeat**
  off / all / one. Repeat one restarts the track when it finishes; **Next** still moves to the next track if there is one.
- **Data saver** (Settings → Playback preferences, streaming quality): your own server sends a smaller
  Ogg Opus stream (64, 96, 128, 256 or 320 kbps) made on the fly by `ffmpeg` with `libopus` over the same SSH
  connection. **`ffmpeg` with libopus is required on the server and the login user must be allowed to run
  commands.** It applies from the next track; seeking restarts the stream at the new position; the server
  encodes ahead of playback into the same temporary cache file (no backpressure); stopping
  or skipping closes the SSH channel, which ends the remote process. Local tracks are never affected.
  Tracks whose known bitrate is at most 110 % of the target play as the original instead (no re-encode).
  For example, at 320 kbps (limit 352 kbps) a 320 kbps MP3 plays as the original, while at 256 kbps (limit 281.6) it and at 128 kbps (limit 140.8) a 160 kbps MP3 are re-encoded.
  **Nothing is written on the server** (no temporary files, cache, logs or pid files); files are only
  read. If the server cannot do it, Shellbeat asks before playing the original quality and never
  switches silently.

### Library

- Artists, Albums and Playlists tabs, search, and album and artist pages. Search keeps focus as results change.
  Album years appear when available. An artist with a single album opens that album directly.
  Compilations in the same release folder use the album-artist tag to appear together without changing individual track credits.
  Albums with the same title and the same artist (album artist, otherwise the track artist) on the same source are one
  album, whatever folder their files are in; standard CD/Disc/Disk subfolders share one album too. They stay separate
  when both have a known year and the years differ, or both have a MusicBrainz release id and the ids differ. Albums
  without a title or artist, and same-titled albums by different artists (two "Greatest Hits"), are never merged.
  The cover comes from any of the album's folders or tracks: cover files first, then embedded pictures, then the online lookup (if enabled).
- **Artist and album matching:** names merge regardless of case, accents, spacing and punctuation
  (AC/DC = ACDC), "&" and "and", a trailing " - Topic", and featured credits (feat./ft./featuring and a
  bare Feat/Ft, with Little Feat kept whole). MusicBrainz IDs merge or separate same-name artists, and
  multi-value artist tags list a track under each artist. Search matches the same way. Tags are never changed.
- Now playing uses the available space for square artwork or lyrics, with a gap between the playback controls and the source card, which shows the format and bitrate being played. Scroll down to the card if the screen is short. The mini player stays visible on Sources.
- **Hide duplicates** (on by default): one copy is kept when artist and title match (ignoring case,
  spaces, punctuation and featured-artist credits) and lengths are within three seconds. Copies in different folders of one merged album are duplicates. Same-titled albums with different credits, known years or release ids do not hide one another’s tracks. When the length of both copies is unknown, file sizes within 5 % count as a match. Ranking: local
  first, then lossless, then higher bitrate, then higher sample rate. Queue and playlist entries that
  point at a hidden copy play the visible one. Control the filter in Settings; the library header
  does not show a hidden-copy count.
- **Playlists** stored on the device (local and SFTP tracks can be mixed), reorderable, exportable as
  M3U8 to `~/Documents/Shellbeat/` (SFTP entries use `sftp://host/path`, never a user name).
  Long-press an artist or album and choose **Add to playlist…** to add the group to an existing or new
  playlist in library order, without changing playback or the queue. Pull down and choose **Select
  multiple** in Artists, Albums, an artist’s album list or an album’s track list to add several rows
  at once. The same track is included only once per selection.
- **Download** from an individual track’s menu (album tracks, queue, playlists, or the Now playing pull-down).
  Choose a writable folder in Music, Downloads, Documents or on a mounted memory card. Shellbeat saves the original
  file with its original name and extension, even in Data saver mode. The progress screen reports success or failure;
  if the name already exists, choose another folder. Nothing is overwritten. You can leave the progress screen and
  reopen it from **Track download status** in the Library pull-down.
  **Download as MP3:** for a non-MP3 track on an SFTP server whose `ffmpeg` has the `libmp3lame` encoder (and where the
  login user may run commands), the download page also has a **Format** selector, for example
  “Original (FLAC, 1,411 kbps)” or “MP3 (320 kbps)”. The server converts the track to a constant-bitrate MP3 at the
  smallest standard rate (32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256 or 320 kbps) that is at least the
  original’s bitrate, at most 320 kbps, and 320 kbps when the bitrate is unknown. Tags and an embedded cover are kept
  where `ffmpeg` can (ID3v2.3). The file is named like the original with `.mp3`; nothing is written on the server,
  and an existing file is never replaced. An MP3 original has no MP3 option (it would only be re-encoded): the
  original is downloaded unchanged. Local tracks and servers without the encoder only offer the original.
- **Tab search**: opens a Songsterr guitar/bass tab search in the browser (optional).

### Covers and lyrics

- Album headers and thumbnails share the same cover. While artwork loads, or when it is missing, a dimmed music note is shown.
- Covers: folder artwork (`cover.jpg`, `folder.jpg`, `front.jpg`), then embedded pictures, then optionally
  MusicBrainz / Cover Art Archive. An online lookup gives up after about 15 seconds; an album without an online
  cover is not asked again for a week, and one whose lookup failed (no network) for an hour. Rescan to retry
  missing folder and embedded covers.
- Lyrics: embedded tags, `.lrc` or `.txt` next to the file, then optionally LRCLIB. Synced lyrics
  highlight and follow the current line; plain lyrics scroll. The lyrics view in Now playing shows where the lyrics came from.
- Now playing shows the cover or the lyrics. Switch with the **Show lyrics** / **Show cover** button or by
  tapping the artwork; the choice is saved (and also set in Settings, **Now playing shows**). Tracks
  without lyrics fall back to the cover. Short plain lyrics and the current synced line are centred in the artwork area.
- Lock screen, headset and Bluetooth media controls through MPRIS (`Amber.Mpris`): title, artist, album,
  cover, progress, play/pause, next/previous and seeking. MPRIS clients can also read and set repeat and shuffle.
- App cover on the Sailfish home screen: dimmed album art (or a music note), title, artist, progress bar
  and play/pause and next actions. Small covers may show only play/pause. With no current track, the
  cover shows the logo, library statistics and a shuffle-all action when music is available.
- English and Finnish user interface.

## Online features

Everything online is **off by default** and has its own switch in Settings. Shellbeat never uploads
music files, file paths, server names or credentials.

| Feature | Sent | To |
|---|---|---|
| Cover art (MusicBrainz / Cover Art Archive) | artist and album name, then a release ID | musicbrainz.org, coverartarchive.org |
| Lyrics (LRCLIB) | artist, title, album and duration of the track | lrclib.net |
| Tab search (Songsterr) | artist and title as a search query, in your browser after you confirm | songsterr.com |

Requests carry a `Shellbeat/<version>` user agent with the project URL. Your SFTP servers are the only
other network destination: connections go only to servers you added.

## Permissions

Declared in the Sailjail profile (`harbour-shellbeat.desktop`):

- **Audio**: play music.
- **Music**, **RemovableMedia**: read local music and save downloaded tracks in Music or on a mounted memory card.
- **Internet**: connect to SFTP servers, and to the online features if you turn them on.
- **Documents**, **Downloads**: pick an SSH key file to import, save downloaded tracks, and write M3U8 playlist exports to
  `~/Documents/Shellbeat/`.

## Install

Download the latest release RPM for your architecture from the
[Releases](https://github.com/jussirantala/harbour-shellbeat/releases/latest) page and install it with
`devel-su pkcon install-local <file>.rpm` or open it in a file manager. Verify the download with
`harbour-shellbeat-<version>.SHA256SUMS` (`sha256sum -c`). The first launch asks you to approve the permissions.

Supported architectures: **aarch64**, **armv7hl** (32-bit ARM) and **i486** (32-bit x86). The packages are built
against the Sailfish SDK 4.6.0.13, so they depend only on libraries that Sailfish OS 4.6 and later provide, and all
three pass the Harbour validator. Shellbeat has been tested on a device with Sailfish OS 5.2 (aarch64) only; it is
not tested on older releases, and the armv7hl and i486 packages are not tested on a device.

How to set up a server: see [docs/server-setup.md](docs/server-setup.md).

## Uninstall

Remove the app with `devel-su pkcon remove harbour-shellbeat`, or long-press its icon in the app grid.
The app's data (settings, library cache, imported keys) stays in
`~/.local/share/io.github.jussirantala/harbour-shellbeat` and
`~/.config/io.github.jussirantala/harbour-shellbeat`; delete those folders to remove it too.

## Build

Build on a Sailfish OS device or in the Sailfish SDK with qmake (Qt 5.6, Silica; requires `lrelease`,
OpenSSL 1.1 or 3 and zlib development files):

```sh
tools/install-hooks.sh          # once after cloning
mkdir build && cd build
qmake ../harbour-shellbeat.pro && make
```

libssh2 1.11.1 is downloaded, checked against a pinned SHA-256 and linked statically by
`3rdparty/build-libssh2.sh`. RPM (the flags work around BusyBox tools on the phone):

```sh
git archive --prefix=harbour-shellbeat-0.5.9/ -o ~/rpmbuild/SOURCES/harbour-shellbeat-0.5.9.tar.gz HEAD
rpmbuild -bb --define '__os_install_post /usr/lib/rpm/brp-compress; /usr/lib/rpm/brp-strip /usr/bin/strip' \
  --define 'debug_package %{nil}' rpm/harbour-shellbeat.spec
```

On an x86_64 Linux host with Docker, `tools/build-docker.sh armv7hl` (or `aarch64`) builds the RPM with the
Sailfish SDK image; see [docs/development.md](docs/development.md).

Tests live in `tests/` (`qmake tests/tests.pro && make && ` run the `tst_*` binaries). Fixtures are
generated at test time.

## Privacy

Shellbeat has no analytics, accounts or advertising. Source settings, the library cache and the play
queue stay in the app's private storage. SFTP passwords, key passphrases and imported keys are stored
there in owner-only files inside the Sailjail sandbox (Sailfish Secrets is not used yet). Secrets are
never logged. See [docs](https://jussirantala.github.io/harbour-shellbeat/security-privacy/).

## Known limitations

- Servers scanned with `ffprobe` keep multi-artist credits whole (`ffprobe` joins repeated values with ";").
- aarch64, armv7hl and i486 are built against the Sailfish SDK 4.6.0.13. Only aarch64 on Sailfish OS 5.2 is tested on a
  device; other releases and architectures are untested.
- Not yet verified on a device in this release: the playlist UI, persistence of settings changed in the
  UI, and the Data saver “play original?” fallback dialog.
- M4A files need a `moov` box (see above). WAV is scanned, but formats beyond those listed are untested.
- Read-ahead has no reconnect yet: if the SSH connection drops mid-track, playback stops at what was
  downloaded and the track fails (automatic reconnect with retry is planned). The cache size is fixed at
  500 MB and the next track is not fetched in advance yet.
- Data saver needs server-side `ffmpeg` with libopus and command access; plain SFTP-only servers play
  original quality only. Download as MP3 needs `ffmpeg` with libmp3lame and command access; otherwise only the
  original can be downloaded. MP3 conversion happens on the server (not for local tracks), the download progress is
  an estimate from the track length, and the MP3 has no Xing header (the stream cannot be rewound); players take the length from the file size, which is exact for constant bitrate.

## Contributing

Pull requests go to `main`. Use [Conventional Commits](https://www.conventionalcommits.org) for commit
messages, enable the hooks with `git config core.hooksPath .githooks`, and run `tools/check.sh` before
pushing.

## Documentation

Project pages: <https://jussirantala.github.io/harbour-shellbeat/>. Changes: [CHANGELOG.md](CHANGELOG.md).

## License

Shellbeat is licensed under the PolyForm Noncommercial License 1.0.0, see [LICENSE.md](LICENSE.md).
The statically linked **libssh2** (BSD-3-Clause) and the system Qt, OpenSSL and zlib libraries keep
their own licenses; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Support

If you like the app, you can support its development through the Sponsor button on GitHub.
