#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// Opt-in online lookups. Nothing here runs unless the user switched the matching feature on; the callers check.
// What leaves the device: MusicBrainz gets "artist" and "album" (search text), Cover Art Archive gets a release id,
// LRCLIB gets artist, title, album and duration. No file paths, server names or credentials.

// "Shellbeat/<version> ( https://github.com/jussirantala/harbour-shellbeat )"
QString onlineUserAgent();

// MusicBrainz release search for an album (JSON). Quotes and backslashes in the names are escaped for the query syntax.
QByteArray musicBrainzSearchUrl(const QString &artist, const QString &album);
// Ids of the best matches (score >= 80), at most `maxIds`. Only well-formed ids are returned.
QStringList parseMusicBrainzReleaseIds(const QByteArray &json, int maxIds);
// https://coverartarchive.org/release/<id>/front-250 (empty for a malformed id)
QByteArray coverArtFrontUrl(const QString &releaseId);

// Blocking HTTPS GET with redirects, bounded size and a timeout. Call off the UI thread. The request runs on a thread
// of its own, so the caller's queued events are not processed during the call. Returns the body for a 200 answer,
// otherwise an empty array. `status` (optional) receives the HTTP status or 0.
QByteArray httpsGet(const QByteArray &url, int *status = nullptr, int timeoutMs = 15000, qint64 maxBytes = 4 * 1024 * 1024);

// Front cover image bytes for an album, empty when there is none. Calls MusicBrainz at most once per second
// (process-wide) and then Cover Art Archive for up to three candidate releases; gives up after about 15 seconds.
// `definitiveMiss` (optional) is set when the services answered and have no cover, as opposed to network trouble.
QByteArray fetchOnlineCover(const QString &artist, const QString &album, bool *definitiveMiss = nullptr);
