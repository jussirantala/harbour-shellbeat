#include "onlinemeta.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#ifndef APP_VERSION_STRING
#define APP_VERSION_STRING "0"
#endif

namespace {
QString luceneQuote(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

bool wellFormedId(const QString &id)
{
    static const QRegularExpression re(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    return re.match(id).hasMatch();
}

QMutex musicBrainzMutex; // guards the two request-slot variables below, never held during a request
QElapsedTimer musicBrainzClock;
qint64 musicBrainzNextSlotMs = 0;
}

QString onlineUserAgent()
{
    return QStringLiteral("Shellbeat/%1 ( https://github.com/jussirantala/harbour-shellbeat )").arg(QStringLiteral(APP_VERSION_STRING));
}

QByteArray musicBrainzSearchUrl(const QString &artist, const QString &album)
{
    QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/release/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("query"), QStringLiteral("release:%1 AND artist:%2").arg(luceneQuote(album), luceneQuote(artist)));
    query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("5"));
    url.setQuery(query);
    // QUrlQuery leaves "+" as it is, and the servers read it as a space ("A + B" became "A   B").
    QByteArray encoded = url.toEncoded();
    encoded.replace('+', "%2B");
    return encoded;
}

QStringList parseMusicBrainzReleaseIds(const QByteArray &json, int maxIds)
{
    QStringList ids;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) return ids;
    const QJsonArray releases = doc.object().value(QStringLiteral("releases")).toArray();
    for (const QJsonValue &value : releases) {
        const QJsonObject release = value.toObject();
        const QString id = release.value(QStringLiteral("id")).toString();
        if (release.value(QStringLiteral("score")).toInt(100) < 80 || !wellFormedId(id) || ids.contains(id)) continue;
        ids.append(id);
        if (ids.size() >= maxIds) break;
    }
    return ids;
}

QByteArray coverArtFrontUrl(const QString &releaseId)
{
    if (!wellFormedId(releaseId)) return {};
    return QByteArray("https://coverartarchive.org/release/") + releaseId.toLatin1() + "/front-250";
}

namespace {
QByteArray httpsGetInEventLoop(const QUrl &target, int *status, int timeoutMs, qint64 maxBytes)
{
    *status = 0;
    QNetworkAccessManager manager;
    QNetworkRequest request(target);
    request.setRawHeader("User-Agent", onlineUserAgent().toUtf8());
    request.setRawHeader("Accept", "application/json, image/*, */*");
    request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    QNetworkReply *reply = manager.get(request);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::downloadProgress, &loop, [&](qint64 received, qint64 total) {
        if (received > maxBytes || total > maxBytes) loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();
    QByteArray body;
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool done = reply->isFinished() && reply->error() == QNetworkReply::NoError && reply->url().scheme() == QLatin1String("https");
    if (done && reply->bytesAvailable() <= maxBytes) body = reply->readAll();
    *status = reply->isFinished() ? code : 0;
    reply->abort();
    return code == 200 ? body : QByteArray();
}

// The request's event loop runs on a thread of its own. Callers include the Qt Quick image reader thread: a nested
// event loop there runs the reader's queued image requests inside this call, and one of them waiting for the online
// cover lookup that is already in progress on the same thread froze every cover until restart.
class HttpsGetThread : public QThread
{
public:
    HttpsGetThread(const QUrl &target, int timeoutMs, qint64 maxBytes) : target(target), timeoutMs(timeoutMs), maxBytes(maxBytes) {}
    QByteArray body;
    int status = 0;

protected:
    void run() override { body = httpsGetInEventLoop(target, &status, timeoutMs, maxBytes); }

private:
    const QUrl target;
    const int timeoutMs;
    const qint64 maxBytes;
};

constexpr qint64 musicBrainzIntervalMs = 1100;
constexpr int coverRequestTimeoutMs = 8000;
constexpr qint64 coverLookupBudgetMs = 15000;

// Reserves the next MusicBrainz request slot (at most one per second, process-wide) and returns how long to wait for
// it.
qint64 reserveMusicBrainzSlot()
{
    QMutexLocker lock(&musicBrainzMutex);
    if (!musicBrainzClock.isValid()) musicBrainzClock.start();
    const qint64 now = musicBrainzClock.elapsed();
    const qint64 slot = qMax(now, musicBrainzNextSlotMs);
    musicBrainzNextSlotMs = slot + musicBrainzIntervalMs;
    return slot - now;
}
}

QByteArray httpsGet(const QByteArray &url, int *status, int timeoutMs, qint64 maxBytes)
{
    if (status) *status = 0;
    const QUrl target = QUrl::fromEncoded(url);
    if (target.scheme() != QLatin1String("https")) return {};
    HttpsGetThread thread(target, timeoutMs, maxBytes);
    thread.start();
    thread.wait();
    if (status) *status = thread.status;
    return thread.body;
}

QByteArray fetchOnlineCover(const QString &artist, const QString &album, bool *definitiveMiss)
{
    if (definitiveMiss) *definitiveMiss = false;
    if (artist.trimmed().isEmpty() || album.trimmed().isEmpty()) return {};
    QElapsedTimer budget;
    budget.start();
    const auto timeoutLeft = [&] { return int(qMin<qint64>(coverRequestTimeoutMs, coverLookupBudgetMs - budget.elapsed())); };
    const qint64 wait = reserveMusicBrainzSlot();
    if (wait > 0) QThread::msleep(ulong(wait));
    if (timeoutLeft() <= 0) return {};
    int searchStatus = 0;
    const QByteArray search = httpsGet(musicBrainzSearchUrl(artist, album), &searchStatus, timeoutLeft());
    if (searchStatus != 200) return {};
    bool allNotFound = true;
    for (const QString &id : parseMusicBrainzReleaseIds(search, 3)) {
        if (timeoutLeft() <= 0) return {};
        int status = 0;
        const QByteArray image = httpsGet(coverArtFrontUrl(id), &status, timeoutLeft());
        if (!image.isEmpty()) return image;
        if (status != 404) allNotFound = false;
    }
    if (definitiveMiss) *definitiveMiss = allNotFound;
    return {};
}
