// Plain Qt test of the stream cache: the download loop (focus jump, gap filling, failure) with a fake reader, and
// StreamCache::acquire (reuse, cancel, failed jobs, shutdown) against a local port that accepts and then drops
// connections, so no real server is needed.

#include "streamcache.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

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
    for (int i = 0; i < size; ++i) data[i] = char((i * 13 + i / 97) & 0xff);
    return data;
}

void testDownloadLoopJumpsAndFillsGaps()
{
    QTemporaryDir dir;
    GrowingFile file;
    CHECK(file.create(dir.path() + "/a.part"));
    const QByteArray data = pattern(1000000);
    std::mutex lock;
    std::vector<qint64> offsets;
    std::thread downloader([&] {
        fillFromReader(file, data.size(), [&](qint64 at, char *buffer, qint64 length) -> qint64 {
            { std::lock_guard<std::mutex> guard(lock); offsets.push_back(at); }
            sleepMs(30);
            const qint64 n = qMin(length, data.size() - at);
            std::copy(data.constData() + at, data.constData() + at + n, buffer);
            return n;
        });
    });
    CHECK(file.waitReady(never) == GrowingFile::Ready);
    char byte[16];
    CHECK(file.read(0, byte, 16, never) == 16); // the first chunk
    CHECK(file.read(700000, byte, 16, never) == 16 && QByteArray(byte, 16) == data.mid(700000, 16)); // a reader beyond the download
    downloader.join();
    CHECK(file.isComplete());
    QByteArray all(data.size(), 0);
    qint64 at = 0;
    while (at < data.size()) { const qint64 got = file.read(at, all.data() + at, data.size() - at, never); if (got <= 0) break; at += got; }
    CHECK(all == data); // the gap before the jump target was filled afterwards
    std::lock_guard<std::mutex> guard(lock);
    CHECK(offsets.size() >= 3 && offsets.front() == 0);
    CHECK(std::find(offsets.begin(), offsets.end(), qint64(700000)) != offsets.end()); // the download jumped to the reader
}

void testDownloadLoopFailureAndCancel()
{
    QTemporaryDir dir;
    GrowingFile failing;
    CHECK(failing.create(dir.path() + "/b.part"));
    fillFromReader(failing, 1000, [](qint64, char *, qint64) -> qint64 { return 0; });
    CHECK(failing.waitReady(never) == GrowingFile::Failed && failing.failure() == GrowingFile::TransferFailure);

    GrowingFile cancelled;
    CHECK(cancelled.create(dir.path() + "/c.part"));
    std::atomic<int> reads{0};
    std::thread downloader([&] {
        fillFromReader(cancelled, 100LL * 1024 * 1024, [&](qint64, char *buffer, qint64 length) -> qint64 { ++reads; sleepMs(5); std::fill(buffer, buffer + length, 0); return length; });
    });
    sleepMs(100);
    cancelled.cancel();
    downloader.join(); // returns at once instead of fetching 100 MB
    CHECK(reads > 0 && reads < 100);
}

// Accepts connections on a loopback port and drops each one after holdMs: the SSH handshake of a job fails then.
class DroppingListener
{
public:
    explicit DroppingListener(int holdMs) : m_holdMs(holdMs)
    {
        m_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof address;
        ::bind(m_fd, reinterpret_cast<sockaddr *>(&address), sizeof address);
        ::listen(m_fd, 8);
        ::getsockname(m_fd, reinterpret_cast<sockaddr *>(&address), &length);
        m_port = ntohs(address.sin_port);
        m_thread = std::thread([this] { run(); });
    }
    ~DroppingListener() { m_stop = true; m_thread.join(); ::close(m_fd); }
    int port() const { return m_port; }

private:
    void run()
    {
        std::vector<std::pair<int, std::chrono::steady_clock::time_point>> held;
        while (!m_stop) {
            pollfd p = {m_fd, POLLIN, 0};
            if (::poll(&p, 1, 50) > 0) held.push_back({::accept(m_fd, nullptr, nullptr), std::chrono::steady_clock::now()});
            for (size_t i = held.size(); i-- > 0;) {
                if (std::chrono::steady_clock::now() - held[i].second < std::chrono::milliseconds(m_holdMs)) continue;
                ::close(held[i].first);
                held.erase(held.begin() + long(i));
            }
        }
        for (auto &h : held) ::close(h.first);
    }
    int m_holdMs;
    int m_fd = -1;
    int m_port = 0;
    std::atomic_bool m_stop{false};
    std::thread m_thread;
};

StreamCache::Request requestFor(int port, const QString &path)
{
    StreamCache::Request request;
    request.source.id = SourceStore::newId();
    request.source.host = QStringLiteral("127.0.0.1");
    request.source.port = port;
    request.source.user = QStringLiteral("test");
    request.path = path;
    return request;
}

void testCanReuse()
{
    CHECK(StreamCache::canReuse(GrowingFile::Opening, GrowingFile::NoFailure));
    CHECK(StreamCache::canReuse(GrowingFile::Ready, GrowingFile::NoFailure));
    CHECK(StreamCache::canReuse(GrowingFile::Failed, GrowingFile::TooLarge));
    CHECK(!StreamCache::canReuse(GrowingFile::Failed, GrowingFile::ConnectFailure));
    CHECK(!StreamCache::canReuse(GrowingFile::Failed, GrowingFile::WriteFailure));
    CHECK(!StreamCache::canReuse(GrowingFile::Cancelled, GrowingFile::NoFailure));
}

void testAcquireReuseCancelAndShutdown()
{
    QTemporaryDir dir;
    DroppingListener listener(1500);
    StreamCache cache;
    CHECK(cache.acquire(requestFor(listener.port(), "x.mp3")) == nullptr); // no directory yet
    CHECK(cache.setDirectory(dir.path() + "/stream"));
    CHECK(!cache.bufferState().active);

    const StreamCache::Request first = requestFor(listener.port(), "one.mp3");
    const std::shared_ptr<StreamJob> a = cache.acquire(first);
    CHECK(a && cache.bufferState().active);
    CHECK(cache.acquire(first) == a); // the same request shares the job

    StreamCache::Request other = first;
    other.path = QStringLiteral("two.mp3");
    const std::shared_ptr<StreamJob> b = cache.acquire(other);
    CHECK(b && b != a);
    CHECK(a->file.isCancelled() && a->file.snapshot().state == GrowingFile::Cancelled); // the old job is cancelled
    CHECK(a->file.waitReady(never) == GrowingFile::Cancelled);

    cache.shutdown(); // Stop / local track / empty queue
    CHECK(b->file.isCancelled());
    CHECK(!cache.bufferState().active);
    CHECK(cache.waitForJobs(20000));
}

void testFailedJobIsReplaced()
{
    QTemporaryDir dir;
    int closedPort = 0;
    {
        DroppingListener listener(10); // only to get a free port number; closed again here
        closedPort = listener.port();
    }
    StreamCache cache;
    CHECK(cache.setDirectory(dir.path() + "/stream"));
    const StreamCache::Request request = requestFor(closedPort, "one.mp3");
    const std::shared_ptr<StreamJob> first = cache.acquire(request);
    CHECK(first && first->file.waitReady(never) == GrowingFile::Failed && first->file.failure() == GrowingFile::ConnectFailure);
    CHECK(!cache.bufferState().active); // a failed job is not "active"
    const std::shared_ptr<StreamJob> second = cache.acquire(request);
    CHECK(second && second != first); // a failed job (other than TooLarge) is retried
    CHECK(second->file.waitReady(never) == GrowingFile::Failed);
    CHECK(cache.waitForJobs(20000));
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testDownloadLoopJumpsAndFillsGaps();
    testDownloadLoopFailureAndCancel();
    testCanReuse();
    testAcquireReuseCancelAndShutdown();
    testFailedJobIsReplaced();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("tst_streamcache: all checks passed\n");
    return 0;
}
