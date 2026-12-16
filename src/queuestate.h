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
