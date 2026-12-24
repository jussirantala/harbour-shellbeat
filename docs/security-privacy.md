---
title: Security and privacy
layout: default
---

# Security and privacy

## Credentials

- Passwords, key passphrases and imported private keys are stored in the app's private data
  directory with file mode 0600 (directory 0700), inside the Sailjail sandbox. Sailfish Secrets is
  not used yet. Secrets are never written to logs.
- The app cannot read `~/.ssh`. You pick a key file from Documents or Downloads; it is copied into
  private storage. Delete the original afterwards.
- Use a dedicated key and a read-only server account (see [Server setup](../server-setup/)).

## Host keys

The first connection to a server shows its host key fingerprint and connects only after you accept it.
Later connections must present the same key; a changed key is refused. The server's edit page then shows the trusted and the new fingerprint and offers **Replace trusted key** after an explicit confirmation. Removing the last server that uses a host and port (as its main or alternative address) forgets its pinned key. Changing a server's main address or port also forgets the old address's pinned key when no other server uses it.

A server's optional alternative address is accepted only when it presents the key pinned for the main address; the alternative address never saves or changes a pin of its own. A different key is refused and is never trusted automatically. The addresses are not written to logs.

## Network access

Shellbeat connects to the SFTP servers you add. A server that is switched off on the Sources page is never contacted. Playback of SFTP tracks goes through a small HTTP
server inside the app that listens on 127.0.0.1 only; the playing track is copied into a temporary file in the app's private cache
directory (deleted when the track changes or the app exits) so that it can be read ahead. With Data saver (or Download as MP3), a command runs over SSH on
your server (`ffmpeg ... -f ogg -`, `ffmpeg ... -f mp3 -`); nothing is written there.

The online features are **off by default**, each with its own switch in Settings:

| Feature | Sent | To |
|---|---|---|
| Cover art | artist and album, then a release ID | musicbrainz.org, coverartarchive.org |
| Lyrics | artist, title, album, duration | lrclib.net |
| Tab search | artist and title as a query, in your browser | songsterr.com |

Music files, file paths, server names and credentials are never sent. There are no analytics,
accounts or ads.

## Permissions

Audio (play music), Music and RemovableMedia (read local music and save tracks), Internet (SFTP and the optional online
features), Documents and Downloads (import a key, save original or MP3-converted tracks, export M3U8 playlists to `~/Documents/Shellbeat/`).
Track downloads use the existing permissions and authenticated, read-only SFTP access. Download as MP3 instead runs
`ffmpeg ... -f mp3 -` over an SSH command channel on your server, like Data saver, and saves its output; it writes nothing on
the server. The destination is chosen in the app and is not logged.
