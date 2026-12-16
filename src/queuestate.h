#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

// A track identified by source id (empty = local file) and path, so it survives rescans.
// title and artist are display snapshots used while the track is not in the library.
struct TrackRef {
    QString sourceId;
    QString path;
    QString title;
    QString artist;
    int origin; // position in the queue before shuffling, plus one; 0 = unknown (never shuffled or added later)
};

// What is persisted of the play queue between runs.
struct QueueState {
    QVector<TrackRef> items;
    int index = -1;          // current item, -1 when the queue is empty
    qint64 positionMs = 0;   // position in the current item
    bool shuffle = false;
    int repeat = 0;          // 0 off, 1 all, 2 one
};

QByteArray serializeQueue(const QueueState &state);
// Tolerates garbage: invalid JSON gives an empty state; index, position and repeat are clamped to valid values.
QueueState parseQueue(const QByteArray &data);

// Index of the nearest available entry from `from` moving by `step` (+1/-1), not counting `from` itself;
// wraps around when `wrap` is set. Returns -1 when there is none.
int nextPlayableIndex(const QVector<bool> &available, int from, int step, bool wrap);

// What happens after the current track `current`:
//  step +1 is "next", -1 is "previous"; userInitiated is a button press, otherwise the track ended by itself.
//  repeat 0 off: stop (-1) after the last track; 1 all: wrap around; 2 one: a track that ended repeats itself, buttons
//  move on (and wrap) like repeat all. Missing tracks are skipped. A queue with only one playable track repeats it
//  under repeat all/one. Returns the index to play, `current` meaning "play it again", or -1 for "stop".
int advanceIndex(const QVector<bool> &available, int current, int step, int repeat, bool userInitiated);

// Shuffle: result[k] is the index of the item to put at position k; `keep` (the playing track) goes first and the rest
// follows in random order. Deterministic for a given seed.
QVector<int> shuffleOrder(int count, int keep, quint32 seed);
// Undo a shuffle: originalPosition[i] is the TrackRef::origin of item i. result[k] is the item to put at position k:
// sorted by original position; items without one (added while shuffled) go last in their current order.
QVector<int> unshuffleOrder(const QVector<int> &originalPosition);
