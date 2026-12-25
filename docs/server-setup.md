---
title: Server setup
layout: default
---

# Server setup

## What the server needs

Nothing special: an ordinary SSH server with the **SFTP subsystem** enabled -
a stock OpenSSH installation is enough. There is no server-side software to
install, no web server and no shares to export; Shellbeat only reads music
files over SFTP.

## Optional: faster scanning with ffprobe

If `ffprobe` (part of FFmpeg) is installed on the server, Shellbeat reads the
tags there instead of downloading parts of every file. Without it, the app
falls back to SFTP. If you cannot install packages, put an `ffprobe` binary in
`~/.local/bin` or `~/bin` of the login user: Shellbeat adds both directories to
`PATH` before looking for it, because non-interactive SSH sessions often do not.

## Optional: Data saver (smaller streams)

Data saver needs `ffmpeg` built with the `libopus` encoder on the server (`ffmpeg -encoders | grep libopus`).
Shellbeat looks for it in `PATH`, `~/.local/bin`, `~/bin` and `/usr/bin`, and the login user must be allowed to
run commands over SSH. When Data saver is on, the server decodes each track and sends Ogg Opus at 64, 96, 128, 256 or
320 kbps through the SSH connection; seeking restarts the stream at the new position, and stopping or skipping
ends the process. Settings → Playback preferences shows per server whether the encoder was found. If it was not,
Shellbeat asks before playing the original file and never falls back silently. Local tracks are never affected. Shellbeat writes nothing on the server: it only reads your files and
streams ffmpeg's output over the SSH channel (no temporary files, cache, logs or pid files).

## Optional: Download as MP3

The download page offers **Download as MP3** for non-MP3 tracks when `ffmpeg` on the server has the `libmp3lame` encoder
(`ffmpeg -encoders | grep libmp3lame`) and the login user may run commands over SSH (same lookup of `ffmpeg` as for Data
saver). Shellbeat checks this once per session, when you open the download page. The server converts the track
to a constant-bitrate MP3 (the smallest standard rate that is at least the original's bitrate, at most 320 kbps; 320 kbps
if unknown) and streams it back; nothing is written on the server. Without the encoder only the original can be downloaded.

## Recommended: a dedicated, read-only user

Create a user that can only read the music, so a mistake in the app or a lost
key cannot touch anything else:

```sh
# on the server
useradd -m -s /usr/sbin/nologin shellbeat
mkdir -p /home/shellbeat/music
# put the collection in /home/shellbeat/music, then make it read-only for that user
```

## Login with a key

Generate a dedicated key (do not reuse your everyday `id_ed25519`):

```sh
# on the machine that holds the music, or on your laptop
ssh-keygen -t ed25519 -f shellbeat
```

Install the public half on the server:

```sh
mkdir -p ~/.ssh && chmod 700 ~/.ssh
cat shellbeat.pub >> ~/.ssh/authorized_keys
chmod 600 ~/.ssh/authorized_keys
```

Then revoke the key on the server if you want to stop the app there, without
affecting anything else that logs in.

### Getting the private key onto the phone

The app runs sandboxed and **cannot read `~/.ssh`**. So:

1. Copy the private key (`shellbeat`, not the `.pub`) to your
   **Downloads** or **Documents** folder, e.g. from the machine you made it on.
2. Open the app and import the key from there; it is stored in the app's own
   data directory.
3. **Delete the copy** in Downloads/Documents once the import is done.

If the key has a passphrase, the passphrase is entered in the app and kept
separately from the key.

## Login with a password

If a key is not convenient, the app also supports username and password
authentication. This is less convenient: the password is sent on every
connection, and server host key checking still applies (see below).

## Host key check

On the first connection to a new server, Shellbeat shows the **host key
fingerprint** and only connects once you accept it. The accepted key is
remembered, and later connections must present the same host key; a changed
fingerprint is treated as a problem to look at, not something to connect
through silently.

If the server was reinstalled, or its host key changed for another good reason, open the
server, tap **Test connection**, compare the trusted and the new fingerprint, and use
**Replace trusted key** (you confirm it with a short undo timer). Removing the last server
that uses a host and port also forgets its pinned key. Changing a server's main address or port
also forgets the old address's pinned key when no other server uses it.

## Editing a server

Saving a server reads only that server again, and only when the change affects what is found there: the address,
port, alternative address, user name, music folder or scan mode. Changing just the name, password, passphrase or
key does not scan anything; the next connection uses the new login. If the Sources page still shows an error from
the old login, scan again from the Sources menu. **Test connection** tries the password or passphrase typed in the
field, or the saved one when the field is empty, and the page says which.

## Alternative address

A server you reach at one address at home and another one away from home (for example over a VPN) can have a second
address. Enter it in the **Alternative address** field of the server (a host name or IP address, optionally `:port`;
without a port the main port is used). It is used when the main address can't be reached, so you never have to edit the
address when you move between networks.

- Shellbeat remembers which address worked last and tries it first; the other one starts after a short head start or as
  soon as the first fails, and the first to connect wins. The choice is forgotten when the network changes.
- The alternative address is only used when it presents the **same host key** as the main address, so trust the main
  address first. The alternative never saves or changes a pin for its own address. A different key is never accepted
  automatically: **Test connection** reports each address separately and shows the keys. If Shellbeat sees a changed
  main key but connects to the trusted alternative, it warns on the Sources page.
- Tracks, playlists, the queue and the cache belong to the server, not to an address; switching address does not rescan
  anything. Now playing shows "Alternative address" on the source line while it is in use.

[Security and privacy](../security-privacy/) covers where the credentials are kept.
