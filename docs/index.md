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

**Version 0.4.0** is available from the
[Releases page](https://github.com/jussirantala/harbour-shellbeat/releases) (aarch64 RPM).
It is built for the Jolla Store but is not in the store yet.

## Features

- **Sources:** SFTP servers and local folders (home Music folder, SD card), merged into one library.
- **Login:** a private key (with optional passphrase), or a username and password.
- **Host key pinning:** the first connection shows the fingerprint and waits for your approval;
  a changed key stops the connection.
- **Fast scanning:** with `ffprobe` on the server (also in `~/.local/bin`) the tags are read there;
  otherwise Shellbeat reads tags over SFTP.
- **Streaming playback with seeking:** FLAC, MP3, AAC/M4A, Ogg Vorbis, Opus. M4A files must be
  complete files with a `moov` box.
- **Queue** with drag-to-reorder, **shuffle** and **repeat** (off / all / one); it survives restarts.
- **Playlists** that can be exported as M3U8.
- **Covers** from folder images, embedded pictures or (optionally) MusicBrainz / Cover Art Archive.
- **Lyrics** from tags, `.lrc` / `.txt` files or (optionally) LRCLIB, with synced highlighting and a
  Cover/Lyrics toggle on Now playing.
- **Tab search** (optional): opens Songsterr in the browser.
- **Sources on/off:** a switch per folder and server hides it from the library and stops all scanning and
  connecting for it; the cached index stays, so turning it on is instant. Its queue and playlist entries are
  greyed out and skipped.
- **Hide duplicates:** local copies first, then lossless, then bitrate, then sample rate. The toggle is
  in Settings; the library header does not display a hidden-copy count.
- **Data saver:** your server sends a smaller Ogg Opus stream (64, 96 or 128 kbps) made with
  `ffmpeg`. It needs `ffmpeg` with libopus on the server, and **nothing is written on the server**. See
  [Server setup](server-setup/).
- **Online features are all off by default.** See [Security and privacy](security-privacy/).
- English and Finnish (the Finnish translation is unfinished).

## Not yet

Lock screen, headset and Bluetooth media controls (MPRIS) are available from version 0.4.1. Only aarch64 is built.

## Pages

- [UI mockups](mockups/) - the design concept the interface follows (mockups, not screenshots).
- [How it works](how-it-works/) - architecture.
- [Server setup](server-setup/) - what the server needs and how to log in with a key.
- [Security and privacy](security-privacy/) - credentials, host keys, network access.
- [Development](development/) - building, tests, releases.

## Source code

The repository is public: <https://github.com/jussirantala/harbour-shellbeat>.

## License

PolyForm Noncommercial 1.0.0. Bundled third-party libraries are listed in
`THIRD-PARTY-NOTICES.md` in the repository.
