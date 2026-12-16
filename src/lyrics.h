#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QString>
#include <QStringList>
#include <QVector>

struct LyricLine {
    LyricLine() = default;
    LyricLine(qint64 timeMs, const QString &text) : timeMs(timeMs), text(text) {}
    qint64 timeMs = 0;
    QString text;
};

struct Lyrics {
    bool synced = false;        // lines carry timestamps
    QVector<LyricLine> lines;   // synced lyrics, sorted by time
    QString plain;              // unsynced text (also filled for synced lyrics, without timestamps)
    bool isEmpty() const { return plain.trimmed().isEmpty() && lines.isEmpty(); }
};

// LRC text with [mm:ss.xx] tags (several tags per line and the [offset:ms] tag are understood); text without any
// timestamp becomes plain lyrics.
Lyrics parseLyricsText(const QString &text);

// Lyrics stored inside the file: ID3 USLT (mp3), Vorbis comment LYRICS/UNSYNCEDLYRICS (flac), MP4 ©lyr (m4a).
// Returns the raw text (possibly LRC) or an empty string. Only the needed ranges are read.
QString embeddedLyricsText(QIODevice &device, const QString &path);

// Sidecar file names next to the track, in order of preference: same base name with .lrc, then .txt.
QStringList lyricsSidecarPaths(const QString &trackPath);

// LRCLIB (https://lrclib.net): request URL for an exact lookup and parsing of its JSON answer.
// Empty fields are omitted; duration 0 is omitted.
QByteArray lrclibGetUrl(const QString &artist, const QString &title, const QString &album, int durationSeconds);
// Prefers syncedLyrics, then plainLyrics. Returns false for errors, instrumental tracks and empty answers.
bool parseLrclibResponse(const QByteArray &json, Lyrics *out);
