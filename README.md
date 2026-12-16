# Shellbeat

A music player for Sailfish OS that plays your music straight from an SSH/SFTP server,
as well as from local folders and the SD card.

Shellbeat scans the tags of your files and builds a proper library of artists and albums
that you can browse, filter and search. No server software is needed: just music files
on a machine you can reach over SSH.

## Planned features

- Sources: SFTP servers and local folders (home Music folder, SD card)
- Login with a private key (with optional passphrase) or with a username and password
- Server host key check, credentials kept in Sailfish Secrets
- Library built from tags: artists, albums, tracks, search and filters, cover art
- Streaming playback with seeking: FLAC, MP3, AAC/M4A, Ogg Vorbis, Opus; the library also scans WAV files
- Play queue that survives restarts, with shuffle (current track keeps playing, turning it off restores the order) and repeat off / all / one
- Playlists stored on the device, exportable as M3U8 (SFTP entries use `sftp://host/path`, never a user name)
- **Hide duplicates** is on by default. The library keeps one copy when artist and title match (ignoring case, spaces, punctuation and featured-artist credits) and lengths are within three seconds. Local copies always win over SFTP copies. Within the same storage type, lossless wins, then higher bitrate, then higher sample rate. Queued and playlist references to hidden copies play the visible copy.
- Drag the handle on a queue or playlist row to reorder it, or use **Move up** / **Move down** in its context menu. Queue **Remove** shows an undo countdown before deleting the row and updating the track count.
- **Data saver** (Settings → Playback preferences): your own server sends a smaller audio stream while you listen: `ffmpeg` with `libopus` on the server produces Ogg Opus (64, 96 or 128 kbps) that is streamed over the same SSH connection. It applies from the next track, seeking restarts the stream at the new position, and the Now playing source line shows e.g. “Opus 96 kbps · Data saver”. Local tracks are never affected. Shellbeat checks each server once per session and Settings shows the result. If the server has no suitable ffmpeg or does not allow commands, Shellbeat asks before playing the original quality and never switches silently. Your music files are only read, never changed, and nothing is ever written on the server (no temporary files, cache, logs or pid files; the originals are only read). Stopping or skipping closes the SSH channel, which ends the remote ffmpeg process.
- Lyrics from file tags or .lrc/.txt next to the file, synced highlighting for LRC
- If a file cannot play, Shellbeat shows “Can’t play this file” and skips forward without repeating or wrapping the queue. Standalone M4A media segments need their initialization data.
- Local and SFTP albums look for folder artwork such as `cover.jpg`, `folder.jpg` or `front.jpg` before embedded art. Rescan to retry missing covers. On portrait screens, Now playing uses the available space for larger art and keeps the playback controls near the bottom.
- In Settings, **Now playing shows** selects cover art (default) or lyrics. Synced lyrics highlight and follow the current line; plain lyrics scroll. Tracks without lyrics still show the cover. When lyrics are available, use **Show lyrics** / **Show cover**, or tap the artwork or lyrics to switch. This saves the same preference as Settings.
- Optional online features, all off by default: cover art (MusicBrainz / Cover Art Archive), lyrics (LRCLIB), guitar and bass tab search (Songsterr, opened in the browser). Settings explain exactly what is sent
- Lock screen and media key controls (MPRIS)
- English and Finnish
- Designed for the Jolla Store (sandboxed, Harbour rules)

## Status

Early development. Nothing to install yet.

## Documentation

See the project pages at <https://jussirantala.github.io/harbour-shellbeat/>.

## License

PolyForm Noncommercial 1.0.0, see [LICENSE.md](LICENSE.md).
Bundled third-party libraries are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Support

If you like the app, you can support its development through the Sponsor button on GitHub.
