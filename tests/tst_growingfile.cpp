// Plain Qt test of the stream read-ahead building blocks: the downloaded range tracker, the growing file that blocks
// readers until bytes arrive (waits, seek beyond the downloaded part, completion, cancel, failure) and the cache cap.

#include "growingfile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <sys/time.h>
#include <ctime>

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

const GrowingFile::Interrupted never = [] { return false; };

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

QByteArray pattern(int size)
{
    QByteArray data(size, 0);
    for (int i = 0; i < size; ++i) data[i] = char((i * 7 + i / 251) & 0xff);
    return data;
}

void testRangeSet()
{
    RangeSet set;
    CHECK(set.total() == 0 && set.contiguousFrom(0) == 0);
    set.add(10, 20);
    set.add(30, 40);
    CHECK(set.contiguousFrom(10) == 10 && set.contiguousFrom(15) == 5 && set.contiguousFrom(20) == 0 && set.contiguousFrom(5) == 0);
    set.add(20, 30); // bridges both
    CHECK(set.contiguousFrom(10) == 30 && set.total() == 30);
    set.add(12, 18); // inside
    CHECK(set.total() == 30);
    set.add(5, 12); // overlaps the start
    CHECK(set.contiguousFrom(5) == 35 && set.contains(5, 40) && !set.contains(4, 40) && set.contains(7, 7));
    qint64 a = 0, b = 0;
    CHECK(set.firstGap(0, 100, &a, &b) && a == 0 && b == 5);
    CHECK(set.firstGap(5, 100, &a, &b) && a == 40 && b == 100);
    CHECK(!set.firstGap(5, 40, &a, &b));
    set.add(60, 70);
    CHECK(set.firstGap(40, 100, &a, &b) && a == 40 && b == 60);
    CHECK(set.firstGap(65, 100, &a, &b) && a == 70 && b == 100);
    set.add(0, 100);
    CHECK(!set.firstGap(0, 100, &a, &b) && set.total() == 100);
}

void testReadWaitsForProducer()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/a.part"));
    const QByteArray data = pattern(300000);
    file.setReady(data.size());
    CHECK(file.waitReady(never) == GrowingFile::Ready && file.size() == data.size());
    std::thread producer([&] {
        sleepMs(150);
        file.write(0, data.constData(), 100000);
        sleepMs(150);
        file.write(100000, data.constData() + 100000, 200000);
    });
    QByteArray out(300000, 0);
    qint64 at = 0;
    while (at < data.size()) {
        const qint64 got = file.read(at, out.data() + at, data.size() - at, never);
        if (got <= 0) break;
        at += got;
    }
    producer.join();
    CHECK(at == data.size() && out == data);
    CHECK(file.isComplete());
    char byte;
    CHECK(file.read(data.size(), &byte, 1, never) == 0); // end of file
    CHECK(file.snapshot().ahead == 0 && file.snapshot().readPosition == data.size());
}

void testSeekBeyondDownloaded()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/b.part"));
    const QByteArray data = pattern(1000);
    file.setReady(data.size());
    file.write(0, data.constData(), 100);
    std::atomic_bool gotFocus{false};
    // A downloader that follows the readers' focus and fills the gap afterwards.
    std::thread producer([&] {
        qint64 focus = -1;
        for (int i = 0; i < 200 && focus < 0; ++i) { sleepMs(10); focus = file.takeFocus(); }
        if (focus < 0) return;
        gotFocus = focus == 700;
        file.write(700, data.constData() + 700, 300);
        qint64 start = 0, end = 0;
        while (file.firstGap(0, &start, &end)) file.write(start, data.constData() + start, end - start);
    });
    char buffer[300];
    CHECK(file.read(700, buffer, 300, never) == 300); // blocks until the producer jumped there
    CHECK(QByteArray(buffer, 300) == data.mid(700, 300));
    CHECK(file.read(0, buffer, 100, never) == 100); // already there: no wait
    producer.join();
    CHECK(gotFocus);
    CHECK(file.isComplete());
    QByteArray all(1000, 0);
    CHECK(file.read(0, all.data(), 1000, never) == 1000 && all == data);
}

// A reader that waits beyond the downloaded part counts as the read position, so "ahead" is 0 and the player shows Buffering.
void testWaitingReaderSetsReadPosition()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/w.part"));
    const QByteArray data = pattern(2000);
    file.setReady(data.size());
    file.write(0, data.constData(), 1000); // [0, N)
    char buffer[100];
    CHECK(file.read(0, buffer, 100, never) == 100);
    CHECK(file.snapshot().ahead == 900); // reading from the downloaded part
    std::thread reader([&] { char b[10]; file.read(1500, b, 10, never); });
    sleepMs(250);
    const GrowingFile::Snapshot waiting = file.snapshot();
    CHECK(waiting.waitingMs > 0 && waiting.readPosition == 1500 && waiting.ahead == 0);
    file.cancel();
    reader.join();
}

void testCancelAndInterrupt()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/c.part"));
    file.setReady(1000);
    qint64 result = 12345;
    std::thread reader([&] { char b[10]; result = file.read(500, b, 10, never); });
    sleepMs(250);
    CHECK(file.snapshot().waitingMs >= 100);
    file.cancel();
    reader.join();
    CHECK(result == -1 && file.isCancelled());

    GrowingFile other;
    CHECK(other.create(dir.path() + "/d.part"));
    other.setReady(1000);
    std::atomic_bool stop{false};
    std::thread interruptedReader([&] { char b[10]; result = other.read(0, b, 10, [&] { return stop.load(); }); });
    sleepMs(150);
    stop = true;
    interruptedReader.join();
    CHECK(result == -1);
    CHECK(other.snapshot().waitingMs == 0);
}

void testFailureKeepsReceivedData()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/e.part"));
    file.setReady(-1);
    const QByteArray data = pattern(500);
    file.write(0, data.constData(), 500);
    file.fail(GrowingFile::TransferFailure);
    char buffer[500];
    CHECK(file.read(0, buffer, 500, never) == 500 && QByteArray(buffer, 500) == data);
    CHECK(file.read(500, buffer, 1, never) == -1);
    CHECK(file.failure() == GrowingFile::TransferFailure);

    GrowingFile failing;
    CHECK(failing.create(dir.path() + "/f.part"));
    std::thread producer([&] { sleepMs(100); failing.fail(GrowingFile::NotFound); });
    CHECK(failing.waitReady(never) == GrowingFile::Failed && failing.failure() == GrowingFile::NotFound);
    producer.join();
}

void testUnknownSizeFinish()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/g.part"));
    file.setReady(-1);
    CHECK(file.size() == -1);
    const QByteArray data = pattern(1000);
    std::thread producer([&] {
        for (int i = 0; i < 10; ++i) { file.write(i * 100, data.constData() + i * 100, 100); sleepMs(20); }
        file.finish();
    });
    QByteArray out;
    char buffer[64];
    for (;;) {
        const qint64 got = file.read(out.size(), buffer, sizeof buffer, never);
        if (got <= 0) { CHECK(got == 0); break; }
        out.append(buffer, int(got));
    }
    producer.join();
    CHECK(out == data && file.size() == 1000 && file.isComplete());
}

void testFileRemovedOnDestruction()
{
    QTemporaryDir dir;
    const QString path = dir.path() + "/h.part";
    {
        GrowingFile file;
        CHECK(file.create(path));
        CHECK(QFile::exists(path));
    }
    CHECK(!QFile::exists(path));
}

void testCacheCap()
{
    QTemporaryDir dir;
    const QString base = dir.path();
    for (int i = 0; i < 4; ++i) {
        QFile f(base + QString("/f%1").arg(i));
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(1000, 'x'));
        f.close();
        const timeval times[2] = {{time(nullptr) - 1000 + i * 100, 0}, {time(nullptr) - 1000 + i * 100, 0}}; // f0 is the oldest
        utimes(QFile::encodeName(f.fileName()).constData(), times);
    }
    CHECK(enforceCacheCap(base, 4000, "f0") == 0);
    CHECK(enforceCacheCap(base, 2500, "f0") == 2); // f0 is kept although it is the oldest; f1 and f2 go
    CHECK(QFile::exists(base + "/f0") && !QFile::exists(base + "/f1") && !QFile::exists(base + "/f2") && QFile::exists(base + "/f3"));
    clearCacheDirectory(base);
    CHECK(QDir(base).entryList(QDir::Files).isEmpty());
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testRangeSet();
    testReadWaitsForProducer();
    testSeekBeyondDownloaded();
    testWaitingReaderSetsReadPosition();
    testCancelAndInterrupt();
    testFailureKeepsReceivedData();
    testUnknownSizeFinish();
    testFileRemovedOnDestruction();
    testCacheCap();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("tst_growingfile: all checks passed\n");
    return 0;
}
