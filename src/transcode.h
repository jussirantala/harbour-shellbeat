#pragma once

#include <QByteArray>
#include <QString>

// Data saver: the SFTP server transcodes a track to Ogg Opus with ffmpeg and the app streams stdout.
// Remote commands are built here. File names are always single-quoted for the remote POSIX shell.

// Single-quotes text for a POSIX shell: ' becomes '\'' so quotes, spaces, $, backticks, ; and newlines stay literal.
QByteArray shellQuote(const QByteArray &text);

// Exit status 0: ffmpeg with the libopus encoder exists. 10: no ffmpeg. 11: ffmpeg without libopus.
QByteArray ffmpegCheckCommand();
const int ffmpegMissingStatus = 10;
const int opusMissingStatus = 11;

// Opus bitrate in kbit/s for the Data saver preset 0 (64), 1 (96), 2 (128), 3 (256), 4 (320); 0 for an invalid preset.
int opusKbpsForPreset(int preset);

// A track plays as the original when its bitrate is at most this percentage of the Opus target.
const int originalPassthroughPercent = 110;

// True if the original at bitrateBps (bits per second, 0 = unknown) is at most 110 % of the Opus target: re-encoding
// would save little data and lose quality. An unknown bitrate is never small enough.
bool originalSmallEnough(int bitrateBps, int opusKbps);

// Decodes the first audio stream of path from startSeconds on and writes Ogg Opus to stdout; exec replaces the shell,
// so closing the SSH channel ends ffmpeg. Returns an empty command for an unusable path (empty or containing NUL)
// or bitrate. Paths that do not start with '/' get a "./" prefix so that a leading '-' cannot be read as an option.
QByteArray ffmpegTranscodeCommand(const QString &path, double startSeconds, int kbps);

// Parses the query of a stream URL ("ss=12.5"). Returns the start in seconds, 0 for an empty query, -1 if invalid.
double parseStartSeconds(const QByteArray &query);
