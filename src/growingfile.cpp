#include "growingfile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVector>
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

void RangeSet::add(qint64 start, qint64 end)
{
    if (end <= start) return;
    auto it = m_ranges.upperBound(start);
    if (it != m_ranges.begin()) {
        auto before = it - 1;
        if (before.value() >= start) { start = before.key(); end = qMax(end, before.value()); it = m_ranges.erase(before); }
    }
    while (it != m_ranges.end() && it.key() <= end) {
        end = qMax(end, it.value());
        it = m_ranges.erase(it);
    }
    m_ranges.insert(start, end);
}

qint64 RangeSet::contiguousFrom(qint64 offset) const
{
    auto it = m_ranges.upperBound(offset);
    if (it == m_ranges.begin()) return 0;
    --it;
    return it.value() > offset ? it.value() - offset : 0;
}

bool RangeSet::contains(qint64 start, qint64 end) const { return end <= start || contiguousFrom(start) >= end - start; }

bool RangeSet::firstGap(qint64 offset, qint64 limit, qint64 *gapStart, qint64 *gapEnd) const
{
    if (offset >= limit) return false;
    const qint64 present = contiguousFrom(offset);
    const qint64 start = offset + present;
    if (start >= limit) return false;
    auto next = m_ranges.upperBound(start);
    *gapStart = start;
    *gapEnd = next == m_ranges.end() ? limit : qMin(limit, next.key());
    return true;
}

qint64 RangeSet::total() const
{
    qint64 sum = 0;
    for (auto it = m_ranges.cbegin(); it != m_ranges.cend(); ++it) sum += it.value() - it.key();
    return sum;
}

GrowingFile::GrowingFile() { m_clock.start(); }

GrowingFile::~GrowingFile()
{
    if (m_fd >= 0) ::close(m_fd);
    if (!m_path.isEmpty()) QFile::remove(m_path);
}

bool GrowingFile::create(const QString &path)
{
    const QByteArray name = QFile::encodeName(path);
    m_fd = ::open(name.constData(), O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (m_fd < 0) return false;
    m_path = path;
    return true;
}

void GrowingFile::setReady(qint64 size)
{
    QMutexLocker lock(&m_mutex);
    if (m_state != Opening) return;
    m_state = Ready;
    m_size = size;
    if (size == 0) m_complete = true;
    m_changed.wakeAll();
}

void GrowingFile::fail(Failure failure)
{
    QMutexLocker lock(&m_mutex);
    if (m_state == Failed || m_state == Cancelled) return;
    m_state = Failed;
    m_failure = failure;
    m_changed.wakeAll();
}

void GrowingFile::cancel()
{
    m_cancelled = true;
    QMutexLocker lock(&m_mutex);
    m_state = Cancelled;
    m_changed.wakeAll();
}

bool GrowingFile::write(qint64 offset, const char *data, qint64 length)
{
    qint64 done = 0;
    while (done < length) {
        const ssize_t rc = ::pwrite(m_fd, data + done, size_t(length - done), off_t(offset + done));
        if (rc <= 0) return false;
        done += rc;
    }
    QMutexLocker lock(&m_mutex);
    m_have.add(offset, offset + length);
    if (m_size >= 0 && m_have.contiguousFrom(0) >= m_size) m_complete = true;
    m_changed.wakeAll();
    return true;
}

void GrowingFile::finish()
{
    QMutexLocker lock(&m_mutex);
    if (m_state != Ready) return;
    if (m_size < 0) m_size = m_have.contiguousFrom(0);
    m_complete = true;
    m_changed.wakeAll();
}

qint64 GrowingFile::takeFocus()
{
    QMutexLocker lock(&m_mutex);
    const qint64 focus = m_focus;
    m_focus = -1;
    return focus;
}

bool GrowingFile::firstGap(qint64 from, qint64 *gapStart, qint64 *gapEnd) const
{
    QMutexLocker lock(&m_mutex);
    return m_size >= 0 && m_have.firstGap(from, m_size, gapStart, gapEnd);
}

GrowingFile::State GrowingFile::waitReady(const Interrupted &interrupted)
{
    QMutexLocker lock(&m_mutex);
    if (m_state == Opening) { ++m_waiters; if (m_waiters == 1) m_waitStartMs = m_clock.elapsed(); }
    bool counted = m_state == Opening;
    while (m_state == Opening) {
        m_changed.wait(&m_mutex, 100);
        if (m_state != Opening) break;
        lock.unlock();
        const bool stop = interrupted && interrupted();
        lock.relock();
        if (stop) break;
    }
    if (counted) --m_waiters;
    return m_state;
}

GrowingFile::Failure GrowingFile::failure() const
{
    QMutexLocker lock(&m_mutex);
    return m_failure;
}

qint64 GrowingFile::size() const
{
    QMutexLocker lock(&m_mutex);
    return m_size;
}

bool GrowingFile::isComplete() const
{
    QMutexLocker lock(&m_mutex);
    return m_complete;
}

qint64 GrowingFile::contiguousLocked(qint64 offset) const
{
    qint64 available = m_have.contiguousFrom(offset);
    if (m_size >= 0) available = qMin(available, qMax<qint64>(0, m_size - offset));
    return available;
}

qint64 GrowingFile::read(qint64 offset, char *buffer, qint64 length, const Interrupted &interrupted)
{
    if (offset < 0 || length <= 0) return -1;
    QMutexLocker lock(&m_mutex);
    bool waiting = false;
    qint64 result = -1;
    for (;;) {
        if (m_state == Cancelled) break;
        const qint64 available = contiguousLocked(offset);
        if (available > 0) { result = qMin(length, available); break; }
        if (m_size >= 0 && offset >= m_size) { result = 0; break; }
        if (m_state == Failed) break;
        if (m_complete) { result = 0; break; }
        if (!waiting) {
            waiting = true;
            if (++m_waiters == 1) m_waitStartMs = m_clock.elapsed();
            m_readPosition = offset; // buffered-ahead is measured from where the player is waiting
            if (m_size >= 0) m_focus = offset; // ask the download to continue here
        }
        m_changed.wait(&m_mutex, 100);
        lock.unlock();
        const bool stop = interrupted && interrupted();
        lock.relock();
        if (stop) break;
    }
    if (waiting) --m_waiters;
    if (result > 0) {
        lock.unlock();
        qint64 done = 0;
        while (done < result) {
            const ssize_t rc = ::pread(m_fd, buffer + done, size_t(result - done), off_t(offset + done));
            if (rc <= 0) { result = done > 0 ? done : -1; break; }
            done += rc;
        }
        lock.relock();
        if (result > 0) m_readPosition = offset + result;
    }
    return result;
}

GrowingFile::Snapshot GrowingFile::snapshot() const
{
    QMutexLocker lock(&m_mutex);
    Snapshot s;
    s.state = m_state;
    s.complete = m_complete;
    s.size = m_size;
    s.readPosition = m_readPosition;
    s.ahead = contiguousLocked(m_readPosition);
    s.waitingMs = m_waiters > 0 ? m_clock.elapsed() - m_waitStartMs : 0;
    return s;
}

int enforceCacheCap(const QString &directory, qint64 capBytes, const QString &keepName)
{
    QFileInfoList files = QDir(directory).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    qint64 total = 0;
    for (const QFileInfo &info : files) total += info.size();
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.lastModified() != b.lastModified() ? a.lastModified() < b.lastModified() : a.fileName() < b.fileName();
    });
    int removed = 0;
    for (const QFileInfo &info : files) {
        if (total <= capBytes) break;
        if (info.fileName() == keepName) continue;
        if (QFile::remove(info.absoluteFilePath())) { total -= info.size(); ++removed; }
    }
    return removed;
}

void clearCacheDirectory(const QString &directory)
{
    const QFileInfoList files = QDir(directory).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &info : files) QFile::remove(info.absoluteFilePath());
}
