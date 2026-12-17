#pragma once

#include "lyrics.h"
#include "queuestate.h"

#include <QThread>

// Looks up lyrics for one track off the UI thread: embedded tags, sidecar files, then (opt-in) LRCLIB.
class LyricsThread : public QThread
{
public:
    LyricsThread(const TrackRef &ref, const QString &album, int durationSeconds, bool online)
        : ref(ref), album(album), durationSeconds(durationSeconds), online(online) {}
    const TrackRef ref;
    const QString album;
    const int durationSeconds;
    const bool online;
    Lyrics result;
    QString origin; // "embedded", "sidecar" or "online" when found
    QString sidecarExtension;
    bool askedOnline = false;

protected:
    void run() override;
};
