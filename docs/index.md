---
title: Shellbeat
layout: default
---

# Shellbeat

Shellbeat is a music player for [Sailfish OS](https://sailfishos.org). It plays your
collection straight from an **SSH/SFTP server**, and also from local folders and
the SD card. It reads the tags in your files and builds one library of
artists and albums that you can browse, filter and search.

No server software has to be installed on the other machine: it only needs to
serve your music files over SSH.

**Current version: 0.5.9**, built for **aarch64**, **armv7hl** (32-bit ARM) and **i486** against the Sailfish SDK 4.6.0.13.
All packages are checked by the Harbour validator. Only aarch64 on Sailfish OS 5.2 has been tested on a device; older
releases, armv7hl and i486 are untested.
Download the RPM for your architecture and the SHA256SUMS file from the
[Releases page](https://github.com/jussirantala/harbour-shellbeat/releases/latest), or build it from source as
described in [Development](development/).

There is also a desktop version for macOS and Windows:
[Shellbeat for desktop](https://jussirantala.github.io/shellbeat-desktop/).

## Screenshots

<div class="gallery" role="region" aria-label="Screenshots" tabindex="0">
    <figure><div class="phone"><img src="{{ '/screenshots/library-albums.png' | relative_url }}" alt="Library, Albums tab" loading="lazy"></div><figcaption>Library: albums with artist and year</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/album.png' | relative_url }}" alt="Album page" loading="lazy"></div><figcaption>Album page</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/download-menu.png' | relative_url }}" alt="Track menu with Download" loading="lazy"></div><figcaption>Download the original file, or as MP3</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/now-playing.png' | relative_url }}" alt="Now playing with cover art" loading="lazy"></div><figcaption>Now playing</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/now-playing-lyrics.png' | relative_url }}" alt="Now playing with synced lyrics" loading="lazy"></div><figcaption>Now playing with synced lyrics</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/queue.png' | relative_url }}" alt="Queue" loading="lazy"></div><figcaption>Queue</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/sources.png' | relative_url }}" alt="Sources with on/off switches" loading="lazy"></div><figcaption>Sources with on/off switches (details hidden)</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/settings.png' | relative_url }}" alt="Playback preferences" loading="lazy"></div><figcaption>Playback preferences</figcaption></figure>
    <figure><div class="phone"><img src="{{ '/screenshots/cover.png' | relative_url }}" alt="App cover with Play and Next actions" loading="lazy"></div><figcaption>App cover</figcaption></figure>
</div>

Screenshots show music stored on the phone and in the cache; server details are removed.

## Features

- **Sources:** SFTP servers and local folders (home Music folder, SD card), merged into one library.
  Album headers and lists show the album year when the tags have one.
- **Alternative address:** an optional second address for a server (for example a VPN address), used only
  with the same host key.
- **Login:** a private key (with optional passphrase), or a username and password.
- **Host key pinning:** the first connection shows the fingerprint and waits for your approval;
  a changed key stops the connection.
- **Fast scanning:** with `ffprobe` on the server (also in `~/.local/bin`) the tags are read there;
  otherwise Shellbeat reads tags over SFTP.
- **Streaming playback with seeking:** FLAC, MP3, AAC/M4A, Ogg Vorbis, Opus. M4A files must be
  complete files with a `moov` box. For local fragmented M4A with a complete segment index,
  Shellbeat uses the full indexed duration rather than the media backend’s first-segment estimate.
- **Queue** with drag-to-reorder, **shuffle** and **repeat** (off / all / one); it survives restarts.
- **Playlists** that can be exported as M3U8. **Add to playlist** works on whole artists and albums, and
  **Select multiple** adds several rows at once.
- **Smart artist matching:** "AC/DC" and "ACDC", "&" and "and", " - Topic" and featured credits are one artist;
  tags are never changed.
- **Now playing** shows the format and bitrate in a card spaced below the playback controls. Scroll down to the card on shorter screens.
- **Covers** from folder images, embedded pictures or (optionally) MusicBrainz / Cover Art Archive. An album uses any cover found in any of its folders or tracks.
- **Lyrics**, in this order: tags embedded in the file, then a `.lrc` / `.txt` file next to the track, then
  (only if you enable it) LRCLIB. Timed lyrics are highlighted while playing; Now playing can show the cover or
  the lyrics and says where the lyrics came from.
- **Lock screen, headset and Bluetooth controls** through MPRIS (play, pause, next, previous, stop, seek,
  repeat and shuffle), plus a home-screen cover with the current track and play/pause and next.
- **Tab search** (optional): opens Songsterr in the browser.
- **Sources on/off:** a switch per folder and server hides it from the library and stops all scanning and
  connecting for it; the cached index stays, so turning it on is instant. Its queue and playlist entries stay stored but are
  hidden (a playlist whose entries all come from switched-off sources is hidden too), and they return when it is
  turned on. If the current track belongs to a source that is off, the player moves to the next available track.
- **Hide duplicates:** on by default; the copy that stays visible is the local one, then lossless, then the
  higher bitrate, then the higher sample rate. Copies in different folders of one album count too (same-titled albums by one artist are merged across folders unless their known years or release ids differ). Only sources that are switched on count. The toggle is in Settings.
- **Read-ahead:** SFTP tracks are downloaded in the background into a temporary file in the app's private cache
  while they play (deleted afterwards), so weak connections cause fewer gaps. If the music still runs out,
  Shellbeat pauses with "Buffering… N %" and continues after about 10 seconds are buffered.
- **Download** an individual track’s original file to a folder you choose, without replacing existing files.
  With `ffmpeg` and `libmp3lame` on the SFTP server you can also choose **Download as MP3** (constant bitrate, at most
  320 kbps, tags and cover kept where possible); the conversion runs on the server and writes nothing there.
- **Data saver:** your server sends a smaller Ogg Opus stream (64, 96, 128, 256 or 320 kbps) made with
  `ffmpeg` (tracks already at or near that bitrate play unchanged). It needs `ffmpeg` with libopus on the server, and **nothing is written on the server**. See
  [Server setup](server-setup/).
- **Online lookups (covers, lyrics, tab search) are opt-in and off by default.** See
  [Security and privacy](security-privacy/).
- **Tags** are read by Shellbeat's own parsers (ID3, Vorbis comments, MP4) or by `ffprobe` on the server;
  no tag library is bundled.
- **Languages:** English and Finnish.
- A refreshed design: inset cards for the playback source and Sources, a docked mini player and a
  dimmed music note where artwork is missing.

## Limitations

The armv7hl and i486 builds, and Sailfish OS releases older than 5.2, are untested on a device. The read-ahead does not reconnect yet when the SSH
connection drops. Seeking in a Data saver stream restarts the stream at the new position, so it can
take a moment.

## Pages

- [How it works](how-it-works/) - architecture.
- [Server setup](server-setup/) - what the server needs and how to log in with a key.
- [Security and privacy](security-privacy/) - credentials, host keys, network access.
- [Development](development/) - building, tests, releases.

## Source code

The repository is public: <https://github.com/jussirantala/harbour-shellbeat>.

## License

PolyForm Noncommercial 1.0.0. Bundled third-party libraries are listed in
`THIRD-PARTY-NOTICES.md` in the repository.
