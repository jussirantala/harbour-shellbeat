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
