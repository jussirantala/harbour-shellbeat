#pragma once

#include <QtGlobal>

class QTcpSocket;
class QThread;

// Helpers for stream connection threads. A paused player stops reading, so the socket must never be dropped just
// because it made no progress; it is dropped only when the player is gone or the thread is asked to stop.

// Queues the data and waits (in short slices) until at most a small amount is still unsent, which bounds the
// socket's write buffer. Returns false when the player disconnected or the thread was interrupted.
bool writeBounded(QTcpSocket &socket, const char *data, qint64 length, const QThread *thread);

// Sends everything that is still queued, then closes the connection from our side. Returns false when the player
// went away or the thread was interrupted before the data was delivered.
bool flushAndClose(QTcpSocket &socket, const QThread *thread);
