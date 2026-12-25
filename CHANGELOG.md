# Changelog

All notable changes to Shellbeat. Versions follow the RPM `Version` in `rpm/harbour-shellbeat.spec`.

## 0.5.10 - 2026-12-25

- Built with the Sailfish OS 5.1 SDK so the packages use OpenSSL 3; OpenSSL 1.1, which 0.5.9 linked, is deprecated in Sailfish OS 5.1 and no longer maintained upstream. Requires Sailfish OS 5.1 or newer. No functional changes.

## 0.5.9 - 2026-12-25

- Saving a server no longer scans everything. A new server, or a changed address, port, alternative address, user name, music folder or scan mode, scans only that server; the local folders and the other servers are left as they are. Changing only the name, password, passphrase or key does not scan at all: the next connection (playback, covers, downloads) uses the new login. A server with no tracks in the library yet is still scanned after any save. A status error from the old login stays until the next scan.
- Switching on a server that was never indexed also scans only that server. After a login change the cover session and its "could not connect" memory are dropped, so covers are fetched with the new login at once.
- **Test connection** says whether it uses the password (or passphrase) typed in the field or the saved one.
- Only the servers that are being scanned show "Waiting to scan…" on the Sources page; the others no longer do during a local or single-server scan.
- Wider Sailfish OS compatibility: the RPMs are built against the Sailfish SDK 4.6.0.13 instead of 5.2.0.15, so they link to OpenSSL 1.1 (`libcrypto.so.1.1`) and glibc 2.30 symbols that Sailfish OS 4.6 and later provide; every requirement resolves in the 4.6.0.13 and 5.2 repositories. The minimum Sailfish OS is no longer stated as 5.2.0.*: Shellbeat is device-tested on 5.2 (aarch64) only, older releases are untested. An **i486** (32-bit x86) package is now built too; like armv7hl it passes the Harbour validator but is not device-tested.

## 0.5.8 - 2026-12-25

- **Download as MP3** for SFTP tracks: when the server has `ffmpeg` with the `libmp3lame` encoder (checked once per session when you open the download page), the download page has a **Format** selector with the original (for example "Original (FLAC, 1,411 kbps)") and "MP3 (320 kbps)". The server converts the track to constant-bitrate MP3 at the smallest standard rate that is at least the original's bitrate, at most 320 kbps (320 kbps when the bitrate is unknown), keeps tags (ID3v2.3) and an embedded cover where ffmpeg can, and streams it over the SSH channel; nothing is written on the server. The file is named like the original with `.mp3`, never replaces an existing file, and a cancelled or failed conversion leaves no partial file. MP3 originals and local tracks only offer the original; so do servers without the encoder. Tags (also those of Opus and Vorbis files) and the cover are readable in the saved file: Shellbeat writes the ID3 tag size that ffmpeg cannot write on a pipe.

## 0.5.7 - 2026-12-25

- Audio output recovery keeps a paused track paused and resumes from the position at the time of the error (the resume seek is no longer lost when the stuck player is stopped).
- M3U8 export writes valid `sftp://[address]` URIs for IPv6 servers.
- Changing a server's main address or port forgets the host key pinned for the old address when no other server uses it.
- A server host name containing spaces, `@`, `#`, `?` or brackets is refused when saving.

## 0.5.6 - 2026-12-24

- Playback recovers when the audio output disappears (for example a Bluetooth headset that disconnects and reconnects): if the track plays but the position stands still for five seconds, or the audio backend reports a resource error, the player is rebuilt at the same position, up to three times, instead of staying silent or skipping the track.

## 0.5.5 - 2026-12-22

- Track menus can download the original local or SFTP audio file to a folder you choose. Downloads preserve the original filename, bypass Data saver and the playback cache, and never overwrite an existing file.
- Now playing leaves more space between the transport controls and the playback source card.

## 0.5.4 - 2026-12-22

- Albums with the same title and artist are now one album even when their files are in different folders (for example a song both in `Classic Soul/` and in a `Greatest Songs` folder). They stay separate when both have a known year and the years differ, or both have a different MusicBrainz release id; same-titled albums by different artists, and albums without a title or artist, are not merged. This replaces the earlier rule that kept same-titled releases in separate folders apart.
- Hide duplicates now also hides the second copy of a song in another folder of the same album. Copies of unknown length are matched by file size (within 5 %).
- An album's cover comes from any of its folders or tracks (cover file, then embedded picture, then online) instead of only the first track, so an album no longer shows the empty placeholder while another of its tracks has art. Covers are cached once per album, so they are read once more after the update.

## 0.5.3 - 2026-12-22

- Tracks of a switched-off source are hidden in the queue and in playlists (they stay stored and return in their places when the source is switched on). Queue and playlist counts, Next and Previous, and reordering and removing only deal with the entries shown. A playlist whose entries all come from switched-off sources is hidden, also from Add to playlist; empty playlists stay, and a new playlist with the same name is a separate one. Exporting a playlist as M3U8 still writes every entry.
- If the current queue entry belongs to a switched-off source (at launch, or when you switch the source off while it is not playing), the mini player, Now playing, the app cover and the lock screen move to the next available track without starting it, or show no track when none is available. "Can't play this file" no longer appears just because the queue only holds tracks of switched-off sources. A track that is playing keeps playing and is skipped afterwards.

- **Data saver** has two new options in Settings → Playback preferences → Data saver sound quality: 256 kbps ("Very high", about 115 MB/h) and 320 kbps ("Maximum", about 144 MB/h). Existing choices (64, 96, 128) and the default (96) are unchanged.
- Data saver plays a track as the original only when its known bitrate is at most 110 % of the target (was 125 %). The limits are 70.4, 105.6, 140.8, 281.6 and 352 kbps for 64, 96, 128, 256 and 320 kbps: a 320 kbps MP3 still plays as the original at 320 kbps, while a 160 kbps MP3 is now re-encoded at 128 kbps.

## 0.5.2 - 2026-12-22

- Punctuation and spacing no longer separate artists: AC/DC, AC-DC, AC DC and ACDC are one artist, "1200 Mic's" and "1200 Mics" too, and Guns N' Roses equals Guns N Roses (Simon & Garfunkel still equals Simon and Garfunkel). Letters and numbers of any script count; names made only of symbols (`!!!`, `÷`) stay separate from each other and from other names. Album titles use the same matching (titles that differ only in case, accents, punctuation and spacing are one title), and search ignores punctuation and spaces too (`acdc` and `ac dc` both find AC/DC). The label shown is still the spelling with the most capitals, then the most tracks, so AC/DC wins over ACDC when it has more tracks. The files' tags are not changed.
- A trailing " - Topic" (YouTube Music) is dropped from artist and album-artist names: "Aaliyah - Topic" is shown and grouped as "Aaliyah". A name that is only "Topic" stays.
- "feat" and "ft" without a dot now split a featured artist too ("5Lan Feat Handy" is filed under 5Lan), when a name follows. Band names that contain the word stay whole: "Little Feat" and "Little Feat & Friends", and any "X Feat Y" when the library has an artist credited just "X Feat". A trailing "Feat" never splits.

## 0.5.1 - 2026-12-22

- Alternative address for SFTP servers (for example the VPN address): used when the main address can't be reached. The address that worked last is tried first, the other starts after a short head start, and the first to connect wins. It is accepted only with the same host key as the main address; the alternative never sets a separate pin, and Sources warns if the main address presents a changed key before the alternative connects. The connection test reports each address; Now playing marks the alternative address while it is in use.
- Artists and albums that differ only in case, extra spaces, invisible characters, full-width forms or typographic quotes and dashes are shown as one (for example ABBA / Abba / abba). The files' tags are not changed.
- Accents no longer separate names: Motörhead and Motorhead, or Hääyö and Haayo, are one artist (and one album title), and search ignores accents too (`motorhead` finds Motörhead). This also merges Finnish ä/a and ö/o. The label shown is the spelling with the most capitals, then the most tracks, then the most accented letters.
- "&" and a standalone "and" are the same in names and titles (Simon & Garfunkel = Simon and Garfunkel); search finds either spelling. Names are never split, so "Earth, Wind & Fire" stays one artist.
- Featured artists no longer make artists of their own: "X feat. Y", "X ft. Y", "X featuring Y" and "X (feat Y)" are filed under X; bare `feat` and `ft` without dots are left alone (for example Little Feat & Friends). The track keeps its full credit and search still finds Y.
- MusicBrainz ids in the tags (Picard) group artists and albums exactly: one artist id is one artist whatever the spelling, same-named artists with different ids stay apart, and one release id is one album. The ids are read from MP3, FLAC, Ogg/Opus and M4A files and from servers with ffprobe; local files are refreshed automatically in the background at launch, and the first server rescan after updating re-reads tags and can take longer. Starting Shellbeat never starts a server scan.
- A tag with several artists (ID3v2.4 with several values, or repeated ARTIST comments in FLAC/Ogg/Opus) lists the track under each of them; the album stays with the first. Single names are never split at `;`, `/`, `&` or commas, and servers scanned with ffprobe keep their credit whole.
- Faster start: local tracks are cached and the saved queue and library are available at once; only changed files are read again.
- Large queues (thousands of tracks) no longer slow the GUI; the playing position is saved with a small write.
- Pausing no longer drops the player's connection to the app's loopback server.
- Quitting cancels running scans and connection checks and no longer waits indefinitely or kills threads.
- A changed SFTP host key can be replaced from the server's page after an explicit confirmation (both fingerprints are shown); removing the last server that uses a host and port forgets its pinned key.
- Removing a server or folder while a scan runs is applied when the scan ends. A listing that hit the depth or file limit is no longer treated as complete. Switching a server from a key to a password deletes the imported key.
- Data saver asks about original quality once (not for every track, and not while the app is in the background); repeated failures stop playback instead of skipping through the queue.
- The cover connection reconnects once when it has gone stale. The playlist and library databases use WAL with immediate write transactions, and adding to a playlist reports a failure.
- Opening an album from the Albums tab shows its title. Online lookups (LRCLIB, MusicBrainz) encode `+` in names correctly. The port is validated before trusting a host key.
- Albums with the same title are kept apart when they come from different release folders (including numbered disc
  subfolders); guest performers no longer split an album whose tracks share an album artist. The duplicate filter no
  longer hides songs of distinct same-title releases.
- Playlist multi-select (pull-down menu → Select multiple) in the artist, album, artist-albums and album-track lists: pick several items
  and add them to a playlist in one step (Finnish labels included).
- Local fragmented M4A files show their full duration when a complete segment index is available.
- Repeat track restarts the track from the beginning instead of pausing when it finishes.
- The library index is rebuilt off the GUI thread while sources are rescanned, so the app no longer hangs.
- The search field keeps keyboard focus while results change.
- Library: the pull-down menu is back at the top of the page, above the tabs and search field, and opens wherever the list is scrolled. Tapping the open tab scrolls its list to the top.
- Now playing shows the bitrate being played next to the format (the file's average for the original, the target bitrate for Data saver; nothing when unknown), and the source and details lines no longer touch.
- Minimum Sailfish OS 5.2.0.*. aarch64 is tested on a device; armv7hl is built and validator-checked but not device-tested.

## 0.5.0 - 2026-12-17

- Read-ahead for SFTP tracks (always on): the playing track is downloaded in full over one SSH/SFTP session into the
  app's private cache (`stream/`, capped at 500 MB, removed on track change and exit) and the loopback server plays
  from that growing file, waiting for bytes that have not arrived yet. Seeking beyond the downloaded part moves the
  download there. Data saver writes the Opus output to the cache and ffmpeg runs ahead of the player. Files over the
  cap or without free space are streamed directly as before. Nothing is written on the server.
- "Buffering… N %" in Now playing, the mini player and the app cover when the player runs out of data; playback
  resumes after about 10 seconds are buffered. Media controls keep reporting Playing.
- Not yet: automatic SSH reconnect, prefetching the next track and cache settings (planned).
- RPM release 8: keep the library responsive while SFTP scan results are indexed, and keep search focused while its results change.
- RPM release 7: resume from the beginning when a track finishes in Repeat one mode.
- RPM release 6: show the full duration of local fragmented M4A tracks when a complete segment index is available.
- RPM release 6: translate the playlist multi-selection action and selected-item count into Finnish.
- RPM release 4: group albums by normalized title and album artist (falling back to track artist), so guest performers do not split an album when its tracks share an album artist tag. If either part of the identity is missing, grouping stays within the same source and folder.
- RPM release 4: regression coverage for the existing **Add to playlist…** action. Long-press an album to add all its visible tracks, or an artist to add only tracks credited to that performer, in library order. Neither action changes playback or the queue.
- RPM release 3: Stop, switching to a local track and emptying the queue now cancel the running download or transcode;
  "Buffering" is no longer shown for local tracks, and seeking beyond the downloaded part shows it correctly. Files
  over 500 MB no longer open an extra SSH session on every seek, a Data saver transcode stops when the disk is full,
  and quitting the app no longer force-kills download threads.
- RPM release 2: "Rescan sources" is gone from the Library pull-down menu so it cannot be triggered by accident; scanning stays under Sources → "Scan all sources".
- RPM release 2: the separate Lyrics page and its Now playing menu item are gone. "Show lyrics" on Now playing now also works for tracks without lyrics and shows "No lyrics found" with the hint about where Shellbeat looked.
- Remove the old UI mockups from the documentation.
- Tapping an artist with exactly one album in the Artists tab opens that album directly instead of the artist page.

## 0.4.3 - 2026-12-17

- Add an on/off switch for every local folder and SFTP server on the Sources page. A source that is off is hidden
  from the library, search, counts and the app cover, is never scanned or connected to, and its queue and playlist
  entries are greyed out and skipped (also by media keys). Its cached index is kept, so switching it on again is
  instant. Sources stay on after upgrading. The duplicate filter only considers sources that are on.
- If the source of the playing track is switched off, that track finishes and is then skipped.
- RPM release 2: Finnish translation of the source switch texts ("Pois päältä", "Kaikki lähteet ovat pois päältä").
- RPM release 3: fix the bright separator bars between every Queue and playlist row (the drag drop indicator was always visible).
- RPM release 3 is also built for armv7hl (32-bit ARM) with the Sailfish SDK Docker image (`tools/build-docker.sh`); it passes the Harbour validator but is untested on a 32-bit device.
- RPM release 4: Data saver plays the original file when its known bitrate is at most 1.25 times the Opus target (re-encoding would save little data and lower quality); Now playing shows the original format with "Original, already small". Tracks with an unknown bitrate are still transcoded.

## 0.4.2 - 2026-12-17

- Show album years from file tags in the library and album header when available.
- Refine artwork spacing, group Now playing controls, and show playback details in a source card.
- Give Sources inset cards and a mini player; place SFTP host and port side by side.
- RPM release 2: reuse album artwork across views, show a dimmed note when artwork is missing, and fill more of tall screens in Now playing.
- RPM release 3: fix covers that stayed blank (and all thumbnails after a rescan) while an online cover lookup was
  running: lookups no longer re-enter the image loader, give up after about 15 seconds and remember failures. The
  music note now shows while artwork loads. Now playing shows the lyrics source. Shorter Data saver text, and the
  quality setting is now called "Data saver sound quality".

## 0.4.1 - 2026-12-17

### Added
- Lock screen, headset and Bluetooth media controls through MPRIS (`Amber.Mpris`), with title, artist,
  album, cover, duration, position, play/pause, next/previous and seek.
- Better app cover: dimmed album art, title, artist, progress bar and previous / play-pause / next
  actions; with an empty queue it shows the logo, library statistics and a shuffle-all action.
- Finnish translation.

### Fixed
- Fix Sailfish app cover actions in RPM release 7: play/pause reflects playback, Next has its own action,
  and idle uses a shuffle icon. Show a dimmed music note instead of initials when artwork is missing.
- Show readable lyrics source labels, including whether a sidecar is `.lrc` or `.txt`.
- Include the Finnish translations for the embedded and sidecar lyrics source labels in RPM release 5.
- Remove the hidden-duplicate count from the library header in RPM release 6; duplicate filtering and its setting are unchanged.
- Centre lyrics in the Now playing artwork area and scroll synced lyrics to the current line.
- Synchronise repeat and shuffle with MPRIS clients in both directions.
- Stop (lock screen, headset, MPRIS) now really stops: playback ends, the track rewinds and the status is
  Stopped; Play then restarts the current track from the beginning. Next at the end of the queue with
  Repeat off stops the same way.
- Next on a one-track queue with Repeat all or Repeat one restarts the track from the beginning, also for
  Data saver streams.
- Next / previous and automatic advance to the next queue track found no playable track, and the saved
  queue was empty after a restart (queue items reached the backend as empty objects).

## 0.4.0 - 2026-12-17

### Added
- **Data saver** (streaming quality): the server sends Ogg Opus at 64, 96 or 128 kbps made by `ffmpeg`
  with `libopus` over the existing SSH connection. Seeking restarts the stream, skipping ends the
  remote process, nothing is written on the server, and Shellbeat asks before playing the original
  quality when the server cannot transcode.

### Fixed
- Incomplete M4A files (no `moov` box) are rejected with “Can’t play this file”; playback skips to the
  next track without repeating or wrapping the queue.
- Crash when leaving an album page while a track was playing; track lists no longer bind to ListModel
  items.
- Wording of Data saver and the “nothing is written on the server” guarantee in Settings and docs.

## 0.3.0 - 2026-12-17

### Added
- Play queue page with drag-to-reorder, undoable remove and restore after restart; shuffle and repeat
  off / all / one with buttons on Now playing.
- Playlists with context-menu add, reorder and M3U8 export to `~/Documents/Shellbeat/`.
- App cover (home screen) with play/pause and next actions; mini player.
- Covers from folder images, embedded pictures and optional MusicBrainz / Cover Art Archive.
- Lyrics from tags, `.lrc` / `.txt` and optional LRCLIB, with synced highlighting; Cover/Lyrics toggle
  on Now playing and a saved default.
- Optional Songsterr tab search (opens the browser).
- Online features, all off by default, with separate switches in Settings.
- **Hide duplicates** (on by default): local first, then lossless, bitrate, sample rate.
- Library tabs, track context menus, tab search field.
- Finnish catalog (unfinished) and English plural forms.

### Fixed
- SFTP sidecar covers shown after a rescan; queue remove left a blank row; Now playing layout on
  portrait screens; app cover bindings follow playback state.

## 0.2.0 - 2026-12-16

### Added
- SFTP sources with libssh2 (statically linked), key or password login, host key confirmation
  (trust on first use, changed keys refused).
- Server-side scan with `ffprobe` (also in `~/.local/bin` and `~/bin`) and an SFTP-only fallback.
- Streaming playback with seeking through a loopback HTTP Range server.
- Album covers, artists and albums tabs, search, Now playing page and queue.

### Fixed
- Settings are stored inside the sandboxed config directory; orphaned imported key files are removed on
  startup.
- Missing `Row.bottomPadding` on older Silica and missing-cover warnings.

## 0.1.0 - 2026-12-16

### Added
- First app skeleton: local folder scan, playback, quality preferences, RPM spec, desktop file and
  icons; repository tooling (license, pre-commit checks, release and Pages workflows, UI mockups).
