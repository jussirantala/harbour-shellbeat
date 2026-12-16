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

QMutex musicBrainzMutex;
QElapsedTimer musicBrainzClock;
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
    return url.toEncoded();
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

QByteArray httpsGet(const QByteArray &url, int *status, int timeoutMs, qint64 maxBytes)
{
    if (status) *status = 0;
    const QUrl target = QUrl::fromEncoded(url);
    if (target.scheme() != QLatin1String("https")) return {};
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
    if (status) *status = reply->isFinished() ? code : 0;
    reply->abort();
    reply->deleteLater();
    return code == 200 ? body : QByteArray();
}

QByteArray fetchOnlineCover(const QString &artist, const QString &album, bool *definitiveMiss)
{
    if (definitiveMiss) *definitiveMiss = false;
    if (artist.trimmed().isEmpty() || album.trimmed().isEmpty()) return {};
    QByteArray search;
    int searchStatus = 0;
    {
        QMutexLocker lock(&musicBrainzMutex);
        if (musicBrainzClock.isValid()) {
            const qint64 wait = 1100 - musicBrainzClock.elapsed();
            if (wait > 0) QThread::msleep(ulong(wait));
        }
        search = httpsGet(musicBrainzSearchUrl(artist, album), &searchStatus);
        musicBrainzClock.restart();
    }
    if (searchStatus != 200) return {};
    bool allNotFound = true;
    for (const QString &id : parseMusicBrainzReleaseIds(search, 3)) {
        int status = 0;
        const QByteArray image = httpsGet(coverArtFrontUrl(id), &status);
        if (!image.isEmpty()) return image;
        if (status != 404) allNotFound = false;
    }
    if (definitiveMiss) *definitiveMiss = allNotFound;
    return {};
}
