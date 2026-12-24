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

// Download as MP3: the server transcodes the original to MP3 with ffmpeg and libmp3lame, and the app saves stdout.

// Exit status 0: ffmpeg with the libmp3lame encoder exists. 10: no ffmpeg. 12: ffmpeg without libmp3lame.
QByteArray ffmpegMp3CheckCommand();
const int mp3EncoderMissingStatus = 12;

// CBR bitrate in kbit/s of a Download as MP3 of an original at bitrateBps (bits per second, 0 = unknown): the smallest
// standard MPEG-1 Layer III rate (32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320) that is at least the
// original's bitrate, at most 320. An unknown bitrate gives 320.
int mp3KbpsForOriginal(int bitrateBps);

// Decodes the first audio stream of path and writes a complete CBR MP3 (ID3v2.3 tags, no Xing header because stdout
// cannot be rewound) to stdout. Tags are taken from the container and from the audio stream, because Ogg Opus and
// Vorbis keep them per stream. With withCover the first video stream (an embedded cover) is copied as an attached
// picture when there is one (the optional-stream "?" is quoted so that no shell can glob it). Because stdout cannot be
// rewound, the ID3 header's size field stays 0 (see TrackDownload::fixUnsizedId3Tag). Returns an empty command for an
// unusable path or a kbps that is not a standard rate. Paths are quoted and prefixed like in ffmpegTranscodeCommand.
QByteArray ffmpegMp3Command(const QString &path, int kbps, bool withCover);

// Parses the query of a stream URL ("ss=12.5"). Returns the start in seconds, 0 for an empty query, -1 if invalid.
double parseStartSeconds(const QByteArray &query);
