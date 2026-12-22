#include "socketwrite.h"

#include <QTcpSocket>
#include <QThread>

namespace {
constexpr qint64 maxQueuedBytes = 256 * 1024;
constexpr int sliceMs = 250;

bool connectionAlive(QTcpSocket &socket, const QThread *thread)
{
    return !thread->isInterruptionRequested() && socket.state() == QAbstractSocket::ConnectedState;
}
}

bool writeBounded(QTcpSocket &socket, const char *data, qint64 length, const QThread *thread)
{
    if (!connectionAlive(socket, thread)) return false;
    if (socket.write(data, length) != length) return false;
    while (socket.bytesToWrite() > maxQueuedBytes) {
        socket.waitForBytesWritten(sliceMs); // false on a timeout as well as on an error: the state tells which
        if (!connectionAlive(socket, thread)) return false;
    }
    return true;
}

bool flushAndClose(QTcpSocket &socket, const QThread *thread)
{
    while (socket.bytesToWrite() > 0) {
        if (!connectionAlive(socket, thread)) return false;
        socket.waitForBytesWritten(sliceMs);
    }
    if (!connectionAlive(socket, thread)) return false;
    socket.disconnectFromHost();
    // The data has left our buffer; give the kernel a moment to deliver it before the socket is destroyed.
    if (socket.state() != QAbstractSocket::UnconnectedState) socket.waitForDisconnected(5000);
    return true;
}
