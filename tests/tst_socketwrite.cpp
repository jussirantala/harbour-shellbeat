// Plain Qt test for the stream connection helpers: a paused reader keeps the connection, the write buffer stays
// bounded, the whole payload is delivered before the close, and a vanished reader or an interrupt ends the wait.

#include "socketwrite.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <atomic>
#include <cstdio>

namespace {
int failures = 0;

void check(bool ok, const char *what, int line)
{
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

constexpr qint64 payloadSize = 64 * 1024 * 1024;

// Accepts one connection on its own thread and writes the payload the way a stream connection does.
class WriterThread : public QThread
{
public:
    explicit WriterThread(qintptr handle) : m_handle(handle) {}
    std::atomic<qint64> maxQueued{0};
    std::atomic<bool> wroteAll{false};
    std::atomic<bool> closedCleanly{false};
    std::atomic<qint64> stalledMs{0};

protected:
    void run() override
    {
        QTcpSocket socket;
        if (!socket.setSocketDescriptor(m_handle)) return;
        QByteArray chunk(128 * 1024, 'x');
        qint64 sent = 0;
        QElapsedTimer stall;
        while (sent < payloadSize) {
            stall.start();
            if (!writeBounded(socket, chunk.constData(), chunk.size(), this)) return;
            stalledMs = qMax<qint64>(stalledMs, stall.elapsed());
            maxQueued = qMax<qint64>(maxQueued, socket.bytesToWrite());
            sent += chunk.size();
        }
        wroteAll = true;
        closedCleanly = flushAndClose(socket, this);
    }

private:
    qintptr m_handle;
};

// Hands the accepted descriptor to a writer thread, like StreamServer does.
class HandOffServer : public QTcpServer
{
public:
    WriterThread *writer = nullptr;

protected:
    void incomingConnection(qintptr handle) override { writer = new WriterThread(handle); }
};

struct Connection {
    HandOffServer server;
    QTcpSocket client;
    WriterThread *writer = nullptr;

    bool open()
    {
        if (!server.listen(QHostAddress::LocalHost, 0)) return false;
        client.setReadBufferSize(64 * 1024); // a paused player lets the kernel buffers fill
        client.connectToHost(QHostAddress::LocalHost, server.serverPort());
        QElapsedTimer timer;
        timer.start();
        while (!server.writer && timer.elapsed() < 5000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        client.waitForConnected(5000);
        writer = server.writer;
        return writer != nullptr;
    }
};

void pause(int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

void testPausedReaderKeepsConnectionAndGetsEverything()
{
    Connection c;
    CHECK(c.open());
    c.writer->start();
    pause(1500); // the "player" is paused: it reads nothing
    CHECK(c.writer->isRunning());
    CHECK(!c.writer->wroteAll);
    CHECK(c.writer->maxQueued <= 256 * 1024 + 128 * 1024); // the write buffer stays bounded
    qint64 received = 0;
    QElapsedTimer timer;
    timer.start();
    while (c.client.state() == QAbstractSocket::ConnectedState && timer.elapsed() < 20000) {
        c.client.waitForReadyRead(100);
        received += c.client.readAll().size();
    }
    received += c.client.readAll().size();
    CHECK(c.writer->wait(5000));
    CHECK(received == payloadSize);
    CHECK(c.writer->wroteAll && c.writer->closedCleanly);
    delete c.writer;
}

void testVanishedReaderEndsTheWait()
{
    Connection c;
    CHECK(c.open());
    c.writer->start();
    pause(300);
    c.client.abort();
    CHECK(c.writer->wait(5000));
    CHECK(!c.writer->wroteAll);
    delete c.writer;
}

void testInterruptEndsTheWait()
{
    Connection c;
    CHECK(c.open());
    c.writer->start();
    pause(300);
    CHECK(c.writer->isRunning());
    c.writer->requestInterruption();
    CHECK(c.writer->wait(5000));
    CHECK(!c.writer->wroteAll);
    delete c.writer;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testPausedReaderKeepsConnectionAndGetsEverything();
    testVanishedReaderEndsTheWait();
    testInterruptEndsTheWait();
    std::puts(failures ? "FAILED" : "tst_socketwrite: all passed");
    return failures ? 1 : 0;
}
