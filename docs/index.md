---
title: Shellbeat
layout: default
---

# Shellbeat

Shellbeat is a music player for [Sailfish OS](https://sailfishos.org). It plays your
collection straight from an **SSH/SFTP server**, and also from local folders and
the SD card. It reads the tags in your files and builds a proper library of
artists and albums that you can browse, filter and search.

No server software has to be installed on the other machine: it only needs to
serve your music files over SSH.

## Features

- **Sources:** SFTP servers and local folders (home Music folder, SD card).
- **Login:** a private key (with optional passphrase), or a username and password.
  Credentials are kept in Sailfish Secrets.
- **Library:** artists, albums and tracks built from file tags, with search,
  filters and cover art.
- **Streaming playback with seeking:** FLAC, MP3, AAC/M4A, Ogg Vorbis, Opus.
- If a file cannot play, Shellbeat shows “Can’t play this file” and skips forward without repeating or wrapping the queue. Standalone M4A media segments need their initialization data.
- Local and SFTP albums look for folder artwork such as `cover.jpg`, `folder.jpg` or `front.jpg` before embedded art. Rescan to retry missing covers. On portrait screens, Now playing uses the available space for larger art and keeps the playback controls near the bottom.
- **Data saver:** your server sends a smaller Ogg Opus stream (64, 96 or 128 kbps, made on the fly with ffmpeg; your files are only read); Shellbeat asks before ever playing the original quality when the server cannot. Local tracks are never affected. See [Server setup](server-setup/).
- **Hide duplicates** is on by default. Matching artists and titles within three seconds of each other are represented by their best-quality copy.
- When hiding duplicates, local copies always win over SFTP copies. Otherwise, lossless wins, then higher bitrate, then higher sample rate.
- Reorder queue and playlist entries using the drag handle or the row context menu.
- Queue **Remove** shows an undo countdown before deleting the row and updating the track count.
- In Settings, **Now playing shows** selects cover art (default) or lyrics. Synced lyrics highlight and follow the current line; plain lyrics scroll. Tracks without lyrics still show the cover. When lyrics are available, tap the artwork, lyrics or toggle button to switch and save the preference.
- **Lock screen and media key controls** (MPRIS).
- Built for the **Jolla Store**: sandboxed and following the Harbour rules.
- Bundled **libssh2** and **TagLib**.

## Status

Early development. The design is described in these pages; there is nothing to
install yet.

## Source code

The repository is public: <https://github.com/jussirantala/harbour-shellbeat>.

## Pages

- [How it works](how-it-works/) - the planned architecture.
- [Server setup](server-setup/) - what the server needs and how to log in with a key.
- [Security and privacy](security-privacy/) - credentials, host keys, network access.
- [Development](development/) - repository layout, checks, releases, license.

## License

PolyForm Noncommercial 1.0.0. Bundled third-party libraries are listed in
`THIRD-PARTY-NOTICES.md` in the repository.
