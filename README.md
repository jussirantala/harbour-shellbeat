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
- Streaming playback with seeking: FLAC, MP3, AAC/M4A, Ogg Vorbis, Opus
- Play queue that survives restarts, with shuffle (current track keeps playing, turning it off restores the order) and repeat off / all / one
- Playlists stored on the device, exportable as M3U8 (SFTP entries use `sftp://host/path`, never a user name)
- Lyrics from file tags or .lrc/.txt next to the file, synced highlighting for LRC
- Local and SFTP albums look for folder artwork such as `cover.jpg`, `folder.jpg` or `front.jpg` before embedded art. Rescan to retry missing covers. On portrait screens, Now playing uses the available space for larger art and keeps the playback controls near the bottom.
- In Settings, **Now playing shows** selects cover art (default) or lyrics. Synced lyrics highlight and follow the current line; plain lyrics scroll. Tracks without lyrics still show the cover. Tap the cover or lyrics to switch for the current app session without changing the saved setting.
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
