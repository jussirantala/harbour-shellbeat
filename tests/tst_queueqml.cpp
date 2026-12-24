#include <QAbstractItemModel>
#include <QQmlComponent>
#include <QJSValue>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QPointer>
#include <QKeyEvent>
#include <QMetaMethod>
#include <QScopedPointer>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QGuiApplication>
#include <QSemaphore>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <functional>

#include "queuestate.h"

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

class PageStackStub : public QObject
{
    Q_OBJECT
public:
    QVariantMap lastProperties;
    QString lastPage;
    Q_INVOKABLE void push(const QVariant &page) { lastPage = page.toString(); lastProperties.clear(); }
    Q_INVOKABLE void push(const QVariant &page, const QVariant &properties) { lastPage = page.toString(); lastProperties = properties.toMap(); }
};

class QueueLibraryStub : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
    Q_PROPERTY(bool downloading MEMBER downloading NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadFileName MEMBER downloadFileName NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadError MEMBER downloadError NOTIFY downloadChanged)
    Q_PROPERTY(double downloadProgress MEMBER downloadProgress NOTIFY downloadChanged)
    Q_PROPERTY(bool downloadAsMp3 MEMBER downloadAsMp3 NOTIFY downloadChanged)
    Q_PROPERTY(bool nowPlayingLyrics MEMBER nowPlayingLyrics NOTIFY nowPlayingLyricsChanged)
public:
    bool downloading = false;
    QString downloadFileName;
    QString downloadError;
    double downloadProgress = -1;
    bool downloadAsMp3 = false;
    QVariantMap downloadChoices; // what downloadOptions reports
    int mp3Checks = 0;
    Q_INVOKABLE QVariantMap downloadOptions(const QString &, const QString &) const { return downloadChoices; }
    Q_INVOKABLE void checkMp3Encoder(const QString &) { ++mp3Checks; }
    Q_INVOKABLE QVariantList downloadFolders(const QString &) const { return {}; }
    Q_INVOKABLE bool canDownloadTrack(const QString &source, const QString &path) const { return isAvailable(source, path); }
    bool scanning() const { return busy; }
    bool busy = true;
    bool nowPlayingLyrics = false;
    QStringList attempts;
    QHash<QString, QString> sourceLabels;
    QSet<QString> offSources; // sources that are switched off: their tracks are not in the library
    QSet<QString> switchedOffSources; // sources switched off on Sources: hidden from the queue (and not in the index)
    Q_INVOKABLE bool isAvailable(const QString &source, const QString &) const { return !offSources.contains(source) && !switchedOffSources.contains(source); }
    Q_INVOKABLE bool isSwitchedOff(const QString &source, const QString &) const { return switchedOffSources.contains(source); }
    Q_INVOKABLE QVariantMap infoFor(const QString &source, const QString &path) const
    {
        return offSources.contains(source) || switchedOffSources.contains(source) ? QVariantMap() : QVariantMap{{QStringLiteral("title"), path}, {QStringLiteral("source"), sourceLabels.value(source)}};
    }
    Q_INVOKABLE QVariantMap playbackPlan(const QString &, const QString &) const { return {{QStringLiteral("mode"), QStringLiteral("original")}, {QStringLiteral("label"), QString()}}; }
    QHash<QString, QUrl> mediaUrls;
    Q_INVOKABLE QUrl urlFor(const QString &, const QString &path) { attempts.append(path); return mediaUrls.value(path); }
    Q_INVOKABLE int advance(const QVariantList &items, int index, int step, int repeat, bool userInitiated) const
    {
        QVector<bool> available;
        for (const QVariant &entry : items) {
            const QVariantMap item = entry.toMap();
            const QString path = item.value(QStringLiteral("path")).toString();
            available.append(!path.isEmpty() && isAvailable(item.value(QStringLiteral("source")).toString(), path));
        }
        return advanceIndex(available, index, step, repeat, userInitiated);
    }
    QVariantMap savedQueue{{QStringLiteral("items"), QVariantList()}, {QStringLiteral("index"), -1}, {QStringLiteral("position"), 0},
                           {QStringLiteral("shuffle"), false}, {QStringLiteral("repeat"), 0}};
    Q_INVOKABLE QVariantMap loadQueue() const { return savedQueue; }
    int queueSaves = 0;
    int positionSaves = 0;
    QVariantList everyItem;
    Q_INVOKABLE QVariantList allItems() const { return everyItem; }
    Q_INVOKABLE void saveQueue(const QVariantList &, int, qint64, bool, int) { ++queueSaves; }
    Q_INVOKABLE void saveQueuePosition(int, int, qint64, bool, int) { ++positionSaves; }
    int streamStops = 0;
    Q_INVOKABLE void stopStreaming() { ++streamStops; }
    QVariantMap stream; // what the read-ahead cache reports
    Q_INVOKABLE QVariantMap streamState() const { return stream; }
    Q_PROPERTY(bool indexingScan MEMBER indexingScan CONSTANT)
    bool indexingScan = false;
    Q_PROPERTY(int trackCount READ trackCount NOTIFY libraryChanged)
    Q_PROPERTY(int activeSourceCount READ trackCount CONSTANT)
    Q_PROPERTY(int sourceCount READ trackCount CONSTANT)
    Q_PROPERTY(int unavailableFolders MEMBER unavailableFolders CONSTANT)
    int unavailableFolders = 0;
    int trackCount() const { return 1; }
    QString searchArtist = QStringLiteral("Sample");
    int manyArtists = 0; // when set, the unfiltered list has this many artists
    Q_INVOKABLE QVariantList artists(const QString &filter) const {
        if (manyArtists > 0 && filter.isEmpty()) {
            QVariantList result;
            for (int i = 0; i < manyArtists; ++i) {
                const QString name = QStringLiteral("Artist %1").arg(i);
                result.append(QVariantMap{{"name", name}, {"label", name}, {"tracks", 1}, {"albums", 1}, {"cover", ""}});
            }
            return result;
        }
        return searchArtist.contains(filter, Qt::CaseInsensitive)
            ? QVariantList{QVariantMap{{"name", searchArtist}, {"label", searchArtist}, {"tracks", 1}, {"albums", 1}, {"cover", ""}}}
            : QVariantList{};
    }
    Q_INVOKABLE QVariantList playlists() const { return {}; }
    Q_INVOKABLE QString coverFileUrl(const QString &) const { return QString(); }
signals:
    void downloadChanged();
    void downloadOptionsChanged(const QString &source);
    void nowPlayingLyricsChanged();
    void scanChanged();
    void sourcesChanged();
    void sourceAddressChanged(const QString &sourceId);
    void libraryChanged();
    void playlistsChanged();
    void lyricsReady(const QString &source, const QString &path, const QVariantMap &result);
};

class SftpSourcePageLibraryStub : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool testing READ testing CONSTANT)
public:
    bool testing() const { return false; }
    Q_INVOKABLE QVariantMap sourceDraft(const QString &) const
    {
        return {{"id", "synthetic"}, {"name", "Example"}, {"host", "main.example.com"}, {"port", 22},
                {"alternative", ""}, {"user", "fixture"}, {"root", "/music"}, {"useKey", false},
                {"scanMode", 0}, {"existing", false}};
    }
    Q_INVOKABLE bool hasSecret(const QString &, const QString &) const { return false; }
    Q_INVOKABLE bool hasKey(const QString &) const { return false; }
    Q_INVOKABLE void testConnection(const QVariantMap &) {}
    Q_INVOKABLE QString trustedHostKey(const QString &host, int port) const
    {
        return host == QStringLiteral("main.example.com") && port == 22 ? QStringLiteral("SHA256:OLD") : QString();
    }
    Q_INVOKABLE void trustHost(const QString &host, int port, const QString &fingerprint)
    {
        trusted = QStringList{host, QString::number(port), fingerprint};
    }
    QStringList trusted;

signals:
    void testFinished(bool ok, const QString &message, const QString &fingerprint, bool needsTrust, bool changedKey,
                      const QString &testedHost, int testedPort);
    void alternativeTestFinished(bool ok, const QString &message, const QString &presentedFingerprint,
                                 const QString &mainFingerprint, bool mismatch);
};

// Silica's Button announces clicked(QQuickMouseEvent*); the page's handlers do not use the event.
bool click(QObject *button)
{
    const QMetaObject *meta = button->metaObject();
    for (int i = 0; i < meta->methodCount(); ++i) {
        const QMetaMethod method = meta->method(i);
        if (method.methodType() != QMetaMethod::Signal || method.name() != "clicked") continue;
        void *noEvent = nullptr;
        return method.parameterCount() == 0 ? method.invoke(button, Qt::DirectConnection)
                                            : method.invoke(button, Qt::DirectConnection, QGenericArgument("QQuickMouseEvent*", &noEvent));
    }
    return false;
}

int sftpHostKeyReviewUsesTestedEndpoint()
{
    SftpSourcePageLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/SftpSourcePage.qml")));
    QScopedPointer<QObject> page(component.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(page);
    QObject *host = nullptr, *port = nullptr, *trust = nullptr, *replace = nullptr;
    for (QObject *item : page->findChildren<QObject *>()) {
        const QString label = item->property("label").toString();
        const QString text = item->property("text").toString();
        if (label == QStringLiteral("Host")) host = item;
        if (label == QStringLiteral("Port")) port = item;
        if (item->metaObject()->indexOfSignal("clicked(QQuickMouseEvent*)") >= 0) {
            if (text == QStringLiteral("Trust this host key")) trust = item;
            if (text == QStringLiteral("Replace trusted key")) replace = item;
        }
    }
    CHECK(host && port && trust && replace);
    CHECK(host->setProperty("text", QStringLiteral("other.example.com")));
    emit library.testFinished(false, QString(), QStringLiteral("SHA256:NEW"), false, true,
                              QStringLiteral("main.example.com"), 22);
    CHECK(page->property("trustedFingerprint").toString() == QStringLiteral("SHA256:OLD"));
    CHECK(!replace->property("enabled").toBool());
    CHECK(host->setProperty("text", QStringLiteral("main.example.com")));
    CHECK(port->setProperty("text", QStringLiteral("22junk")));
    CHECK(!replace->property("enabled").toBool());
    CHECK(port->setProperty("text", QStringLiteral("22")));
    CHECK(replace->property("enabled").toBool());

    emit library.testFinished(false, QString(), QStringLiteral("SHA256:NEW"), true, false,
                              QStringLiteral("main.example.com"), 22);
    CHECK(port->setProperty("text", QStringLiteral("2222")));
    CHECK(!trust->property("enabled").toBool());
    CHECK(click(trust));
    CHECK(library.trusted.isEmpty());
    CHECK(port->setProperty("text", QStringLiteral("22")));
    CHECK(click(trust));
    CHECK((library.trusted == QStringList{QStringLiteral("main.example.com"), QStringLiteral("22"), QStringLiteral("SHA256:NEW")}));
    return 0;
}

class QueueQmlTest : public QObject
{
    Q_OBJECT
public:
    int removeAtUpdatesRowsAndCount();
private slots:
    void onCountChanged() { ++countChanges; }
private:
    int countChanges = 0;
};

int QueueQmlTest::removeAtUpdatesRowsAndCount()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    if (!window) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(window);

    QVariantList refs;
    for (const QString &path : {QStringLiteral("first.mp3"), QStringLiteral("middle.mp3"), QStringLiteral("last.mp3")})
        refs.append(QVariantMap{{QStringLiteral("path"), path}});
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    auto *model = qobject_cast<QAbstractItemModel *>(window->property("queueModel").value<QObject *>());
    CHECK(model);
    CHECK(window->property("queueCount").toInt() == 3);
    int rowEvents = 0;
    connect(model, &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [&](const QModelIndex &parent, int first, int last) {
        if (rowEvents == 0 && !parent.isValid() && first == 1 && last == 1 && model->rowCount() == 3)
            rowEvents = 1;
    });
    connect(model, &QAbstractItemModel::rowsRemoved, this,
            [&](const QModelIndex &parent, int first, int last) {
        if (rowEvents == 1 && !parent.isValid() && first == 1 && last == 1 && model->rowCount() == 2)
            rowEvents = 2;
    });
    CHECK(connect(window.data(), SIGNAL(queueCountChanged()), this, SLOT(onCountChanged())));
    const int pathRole = model->roleNames().key("path", -1);
    CHECK(pathRole >= 0);
    const QPersistentModelIndex last(model->index(2, 0));

    CHECK(QMetaObject::invokeMethod(window.data(), "removeAt", Q_ARG(QVariant, 1)));

    CHECK(rowEvents == 2);
    CHECK(countChanges == 1);
    CHECK(window->property("queueCount").toInt() == 2);
    CHECK(model->rowCount() == 2);
    CHECK(last.row() == 1);
    CHECK(last.data(pathRole).toString() == QStringLiteral("last.mp3"));
    std::puts("Queue row and count notifications passed");
    return 0;
}

int skipsUnplayableTracksWithoutRepeating()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);

    QVariantList refs;
    for (const QString &path : {QStringLiteral("segments.m4a"), QStringLiteral("truncated.m4a")})
        refs.append(QVariantMap{{QStringLiteral("path"), path}});
    CHECK(window->setProperty("repeatMode", 2));
    CHECK(QMetaObject::invokeMethod(window.data(), "playQueue", Q_ARG(QVariant, refs), Q_ARG(QVariant, 0)));
    CHECK(window->property("showPlaybackError").toBool());
    CHECK(library.attempts.size() == 1); // Must not advance in the error callback.
    QEventLoop loop;
    QTimer::singleShot(200, &loop, SLOT(quit()));
    loop.exec();
    CHECK(library.attempts == (QStringList() << "segments.m4a" << "truncated.m4a"));
    CHECK(window->property("queueIndex").toInt() == 1);
    CHECK(window->property("playbackFailed").toBool());
    CHECK(!window->property("playing").toBool());
    std::puts("Unplayable tracks skipped without wrapping or repeating");
    return 0;
}

// Going offline: every track of a server fails; the app stops after a few instead of running through the queue.
int failureStreakStopsSkipping()
{
    QueueLibraryStub library;
    library.busy = false;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QVariantList refs;
    for (int i = 0; i < 12; ++i)
        refs.append(QVariantMap{{QStringLiteral("source"), QStringLiteral("S")}, {QStringLiteral("path"), QStringLiteral("t%1.mp3").arg(i)}});
    CHECK(QMetaObject::invokeMethod(window.data(), "playQueue", Q_ARG(QVariant, QVariant(refs)), Q_ARG(QVariant, 0)));
    QEventLoop loop;
    QTimer::singleShot(500, &loop, SLOT(quit()));
    loop.exec();
    CHECK(library.attempts.size() == 5);
    CHECK(window->property("queueIndex").toInt() == 4);
    CHECK(window->property("playbackFailed").toBool());
    std::puts("Skipping stops after five failures in a row");
    return 0;
}

int mprisFollowsAndControlsPlayback()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QObject *mpris = window->findChild<QObject *>(QStringLiteral("mpris"));
    CHECK(mpris);
    CHECK(mpris->property("identity").toString() == QStringLiteral("Shellbeat"));
    CHECK(mpris->property("desktopEntry").toString() == QStringLiteral("harbour-shellbeat"));
    CHECK(mpris->property("canControl").toBool());
    CHECK(mpris->property("hasLoopStatus").toBool());
    CHECK(mpris->property("hasShuffle").toBool());
    CHECK(QMetaObject::invokeMethod(window.data(), "cycleRepeat"));
    CHECK(mpris->property("loopStatus").toInt() == 2); // Playlist
    CHECK(QMetaObject::invokeMethod(mpris, "loopStatusRequested", Q_ARG(int, 1))); // Track
    CHECK(window->property("repeatMode").toInt() == 2);
    CHECK(mpris->property("loopStatus").toInt() == 1);
    CHECK(QMetaObject::invokeMethod(mpris, "loopStatusRequested", Q_ARG(int, 0))); // None
    CHECK(window->property("repeatMode").toInt() == 0);
    CHECK(QMetaObject::invokeMethod(window.data(), "setShuffle", Q_ARG(QVariant, true)));
    CHECK(mpris->property("shuffle").toBool());
    CHECK(QMetaObject::invokeMethod(mpris, "shuffleRequested", Q_ARG(bool, false)));
    CHECK(!window->property("shuffle").toBool());
    CHECK(!mpris->property("shuffle").toBool());
    CHECK(!mpris->property("canPlay").toBool()); // empty queue
    CHECK(mpris->property("playbackStatus").toInt() == 0); // Stopped

    QVariantList refs;
    for (const QString &path : {QStringLiteral("a.mp3"), QStringLiteral("b.mp3")})
        refs.append(QVariantMap{{QStringLiteral("path"), path}});
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 0));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(mpris->property("canPlay").toBool());
    CHECK(mpris->property("canPause").toBool());
    CHECK(mpris->property("canGoNext").toBool());
    CHECK(mpris->property("playbackStatus").toInt() == 2); // Paused
    QObject *metaData = mpris->property("metaData").value<QObject *>();
    CHECK(metaData);
    CHECK(metaData->property("title").toString() == QStringLiteral("a.mp3"));
    CHECK(metaData->property("trackId").toString().startsWith(QStringLiteral("/io/github/jussirantala/shellbeat/track/")));
    const QString firstTrackId = metaData->property("trackId").toString();

    CHECK(QMetaObject::invokeMethod(mpris, "nextRequested"));
    CHECK(window->property("queueIndex").toInt() == 1);
    CHECK(metaData->property("title").toString() == QStringLiteral("b.mp3"));
    CHECK(metaData->property("trackId").toString() != firstTrackId);
    CHECK(!mpris->property("canGoNext").toBool()); // last track, repeat off

    CHECK(QMetaObject::invokeMethod(window.data(), "clearQueue"));
    CHECK(mpris->property("playbackStatus").toInt() == 0);
    CHECK(metaData->property("title").toString().isEmpty());
    std::puts("MPRIS state follows the queue and next request is handled");
    return 0;
}

int stopAndSingleTrackNext()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QObject *mpris = window->findChild<QObject *>(QStringLiteral("mpris"));
    CHECK(mpris);
    QVariantList refs;
    refs.append(QVariantMap{{QStringLiteral("path"), QStringLiteral("only.mp3")}});
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 0));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 5000)));
    CHECK(mpris->property("playbackStatus").toInt() == 2); // Paused

    // Stop rewinds and reports Stopped; the track stays current and playable.
    CHECK(QMetaObject::invokeMethod(mpris, "stopRequested"));
    CHECK(mpris->property("playbackStatus").toInt() == 0);
    CHECK(window->property("position").toInt() == 0);
    CHECK(window->property("hasTrack").toBool());
    CHECK(mpris->property("canPlay").toBool());
    // Play afterwards restarts the current track from 0.
    CHECK(QMetaObject::invokeMethod(window.data(), "togglePlayback"));
    CHECK(library.attempts == (QStringList() << "only.mp3"));
    CHECK(!window->property("stopped").toBool());

    // Repeat off: Next on the last track stops at the end without crashing.
    library.attempts.clear();
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(QMetaObject::invokeMethod(mpris, "nextRequested"));
    CHECK(mpris->property("playbackStatus").toInt() == 0);
    CHECK(window->property("queueIndex").toInt() == 0);
    CHECK(library.attempts.isEmpty());

    // Repeat all and Repeat one: Next on a one-track queue starts the same track again.
    for (int mode : {1, 2}) {
        library.attempts.clear();
        CHECK(window->setProperty("repeatMode", mode));
        CHECK(QMetaObject::invokeMethod(mpris, "nextRequested"));
        CHECK(window->property("queueIndex").toInt() == 0);
        CHECK(library.attempts == (QStringList() << "only.mp3"));
        CHECK(!window->property("stopped").toBool());
    }
    std::puts("Stop rewinds; Next on a one-track queue restarts or stops");
    return 0;
}

static bool waitFor(const std::function<bool()> &condition, int timeoutMs)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (!condition() && elapsed.elapsed() < timeoutMs) {
        QEventLoop loop;
        QTimer::singleShot(20, &loop, SLOT(quit()));
        loop.exec();
    }
    return condition();
}

int naturalEndRepeatsOrStops()
{
    QTemporaryDir fixtures;
    CHECK(fixtures.isValid());
    QFile wave(fixtures.path() + QStringLiteral("/silence.wav"));
    CHECK(wave.open(QIODevice::WriteOnly));
    const QByteArray silence(2400 * 8 * 2, '\0'); // 2.4 s, mono, 8 kHz, signed 16-bit PCM
    QDataStream out(&wave);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + silence.size());
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(16000) << quint16(2) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(silence.size());
    out.writeRawData(silence.constData(), silence.size());
    CHECK(out.status() == QDataStream::Ok);
    wave.close();

    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QObject *player = window->findChild<QObject *>(QStringLiteral("player"));
    QObject *mpris = window->findChild<QObject *>(QStringLiteral("mpris"));
    CHECK(player && mpris);
    CHECK(player->setProperty("muted", true));
    const QString first = QStringLiteral("first.wav");
    const QString second = QStringLiteral("second.wav");
    const QString secondFile = fixtures.path() + QStringLiteral("/second.wav");
    CHECK(QFile::copy(wave.fileName(), secondFile));
    library.mediaUrls.insert(first, QUrl::fromLocalFile(wave.fileName()));
    library.mediaUrls.insert(second, QUrl::fromLocalFile(secondFile));
    const QVariantList refs{QVariantMap{{QStringLiteral("path"), first}}, QVariantMap{{QStringLiteral("path"), second}}};
    auto playingAt = [&](int low, int high) {
        const int position = window->property("position").toInt();
        return window->property("playing").toBool() && position >= low && position < high;
    };

    CHECK(QMetaObject::invokeMethod(mpris, "loopStatusRequested", Q_ARG(int, 1))); // Track
    CHECK(QMetaObject::invokeMethod(window.data(), "playQueue", Q_ARG(QVariant, refs), Q_ARG(QVariant, 0)));
    CHECK(waitFor([&] { return playingAt(1500, 2400); }, 5000));
    CHECK(waitFor([&] { return playingAt(0, 1000); }, 5000));
    CHECK(waitFor([&] { return playingAt(1500, 2400); }, 5000));
    CHECK(library.attempts == (QStringList() << first << first));
    CHECK(window->property("queueIndex").toInt() == 0);
    CHECK(mpris->property("playbackStatus").toInt() == 1); // Playing

    CHECK(QMetaObject::invokeMethod(mpris, "nextRequested")); // Manual Next ignores Track repeat.
    CHECK(window->property("queueIndex").toInt() == 1);
    CHECK(QMetaObject::invokeMethod(mpris, "loopStatusRequested", Q_ARG(int, 2))); // Playlist
    CHECK(waitFor([&] { return window->property("queueIndex").toInt() == 0 && playingAt(0, 1000); }, 5000));
    CHECK(library.attempts == (QStringList() << first << first << second << first));
    CHECK(QMetaObject::invokeMethod(mpris, "pauseRequested"));
    CHECK(mpris->property("playbackStatus").toInt() == 2); // Paused
    CHECK(!waitFor([&] { return window->property("playing").toBool() || library.attempts.size() != 4; }, 2600));
    CHECK(mpris->property("playbackStatus").toInt() == 2);

    CHECK(QMetaObject::invokeMethod(mpris, "loopStatusRequested", Q_ARG(int, 0))); // None
    CHECK(QMetaObject::invokeMethod(mpris, "nextRequested"));
    CHECK(waitFor([&] { return playingAt(1500, 2400); }, 5000));
    CHECK(waitFor([&] { return mpris->property("playbackStatus").toInt() == 0; }, 5000));
    CHECK(window->property("queueIndex").toInt() == 1);
    CHECK(window->property("position").toInt() == 0);
    CHECK(library.attempts == (QStringList() << first << first << second << first << second));
    std::puts("Natural end: Track repeat plays from the beginning, Playlist wraps, Pause stays paused, and None stops");
    return 0;
}

static QQuickItem *findLyric(QQuickItem *item, const QString &text)
{
    if (item->property("text").toString() == text) return item;
    for (QQuickItem *child : item->childItems()) {
        if (QQuickItem *match = findLyric(child, text)) return match;
    }
    return nullptr;
}

int lyricsViewCentresPlainAndSyncedLyrics()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent appComponent(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(appComponent.create());
    CHECK(window);
    CHECK(window->setProperty("currentKey", QStringLiteral("\nlyrics.mp3")));
    QQmlContext context(engine.rootContext());
    context.setContextProperty(QStringLiteral("__silica_applicationwindow_instance"), window.data());
    QQmlComponent lyricsComponent(&engine, QUrl(QStringLiteral("qrc:/qml/LyricsView.qml")));
    QScopedPointer<QObject> lyrics(lyricsComponent.create(&context));
    if (!lyrics) std::fprintf(stderr, "%s\n", qPrintable(lyricsComponent.errorString()));
    auto *view = qobject_cast<QQuickItem *>(lyrics.data());
    CHECK(view);
    view->setWidth(400);
    view->setHeight(440);
    CHECK(view->setProperty("centerLyrics", true));
    emit library.lyricsReady(QString(), QStringLiteral("lyrics.mp3"), {{"found", true}, {"synced", false}, {"plain", "Plain lyric"},
                                                                        {"origin", "embedded"}});
    CHECK(view->property("sourceText").toString() == QStringLiteral("Source: File tags"));
    auto centred = [&](const QString &text) {
        auto *line = findLyric(view, text);
        return line && qAbs(line->mapToItem(view, QPointF(0, line->height() / 2)).y() - view->height() / 2) <= 1;
    };
    CHECK(centred(QStringLiteral("Plain lyric")));

    QVariantList lines{QVariantMap{{"t", 0}, {"text", "First lyric"}},
                       QVariantMap{{"t", 1000}, {"text", "Last lyric"}}};
    emit library.lyricsReady(QString(), QStringLiteral("lyrics.mp3"), {{"found", true}, {"synced", true}, {"lines", lines},
                                                                        {"origin", "sidecar"}, {"sidecarExtension", ".lrc"}});
    CHECK(view->property("sourceText").toString() == QStringLiteral("Source: .lrc file next to the track"));
    CHECK(centred(QStringLiteral("First lyric")));
    CHECK(QMetaObject::invokeMethod(window.data(), "seek", Q_ARG(QVariant, 1000)));
    CHECK(view->property("activeLine").toInt() == 1);
    CHECK(centred(QStringLiteral("Last lyric")));
    std::puts("Artwork lyrics centre the plain text and the first and last timed lines");
    return 0;
}

// Hands out a 2x2 picture once released, so the test can look at AlbumCover while the image is still loading.
class HeldImageProvider : public QQuickImageProvider
{
public:
    HeldImageProvider() : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading) {}
    QSemaphore release;
    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        release.acquire();
        if (id == QLatin1String("missing")) return QImage();
        QImage image(2, 2, QImage::Format_RGB32);
        image.fill(Qt::red);
        if (size) *size = image.size();
        return image;
    }
};

int albumCoverShowsNoteUntilArtIsReady()
{
    QQmlEngine engine;
    auto *provider = new HeldImageProvider;
    engine.addImageProvider(QStringLiteral("held"), provider);
    // On a failed check, let the reader thread finish so that the engine can be destroyed.
    struct ReleaseOnExit { HeldImageProvider *provider; ~ReleaseOnExit() { provider->release.release(10); } } releaseOnExit{provider};
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/AlbumCover.qml")));
    QScopedPointer<QObject> cover(component.create());
    if (!cover) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(cover.data());
    CHECK(item && !item->childItems().isEmpty());
    QQuickItem *note = item->childItems().first();
    auto waitFor = [](const std::function<bool()> &done) {
        for (int i = 0; i < 200 && !done(); ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(10);
        }
        return done();
    };
    CHECK(note->isVisible()); // empty source
    CHECK(item->setProperty("source", QStringLiteral("image://held/art")));
    CHECK(waitFor([&] { return note->isVisible() && !item->property("hasArt").toBool(); })); // loading
    provider->release.release();
    CHECK(waitFor([&] { return item->property("hasArt").toBool(); }));
    CHECK(!note->isVisible());
    CHECK(item->setProperty("source", QStringLiteral("image://held/missing")));
    CHECK(note->isVisible());
    provider->release.release();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
    CHECK(waitFor([&] { return !item->property("hasArt").toBool() && note->isVisible(); })); // failed
    std::puts("Album covers show the note while loading, after a failure and without a source");
    return 0;
}

int coverActionsFollowPlayback()
{
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"qml(
        import QtQuick 2.0
        import "."
        CoverPage {
            property QtObject library: QtObject {
                property bool scanning: false
                property int trackCount: 2
                property int sourceCount: 1
            }
            window: QtObject {
                property bool hasTrack: false
                property bool playing: false
                property var nowPlaying: ({})
                property string playingTitle: ""
                property int position: 0
                property int duration: 0
                property int nextCalls: 0
                property int shuffledItems: 0
                function togglePlayback() { playing = !playing }
                function next() { ++nextCalls }
                function allLibraryItems() { return [1, 2] }
                function playShuffled(items) { shuffledItems = items.length }
            }
        }
    )qml", QUrl(QStringLiteral("qrc:/qml/CoverActionsTest.qml")));
    QScopedPointer<QObject> cover(component.create());
    if (!cover) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(cover);
    auto *window = cover->property("window").value<QObject *>();
    CHECK(window);
    QObject *idle = nullptr;
    QObject *playback = nullptr;
    for (QObject *child : cover->children()) {
        if (child->metaObject()->indexOfProperty("actions") < 0) continue;
        if (child->property("enabled").toBool()) {
            CHECK(!idle);
            idle = child;
        } else {
            CHECK(!playback);
            playback = child;
        }
    }
    CHECK(idle && playback);
    auto actions = [](QObject *list) {
        QList<QObject *> result;
        for (QObject *child : list->children()) {
            if (child->metaObject()->indexOfProperty("iconSource") >= 0) result.append(child);
        }
        return result;
    };
    const auto idleActions = actions(idle);
    const auto playbackActions = actions(playback);
    CHECK(idleActions.count() == 1);
    CHECK(playbackActions.count() == 2);
    auto icon = [](QObject *action) { return action->property("iconSource").toUrl().toString(); };
    CHECK(icon(idleActions.at(0)) == QStringLiteral("image://theme/icon-cover-shuffle"));
    CHECK(QMetaObject::invokeMethod(idleActions.at(0), "triggered"));
    CHECK(window->property("shuffledItems").toInt() == 2);

    CHECK(window->setProperty("hasTrack", true));
    CHECK(!idle->property("enabled").toBool());
    CHECK(playback->property("enabled").toBool());
    CHECK(icon(playbackActions.at(0)) == QStringLiteral("image://theme/icon-cover-play"));
    CHECK(icon(playbackActions.at(1)) == QStringLiteral("image://theme/icon-cover-next-song"));
    CHECK(window->setProperty("playing", true));
    CHECK(icon(playbackActions.at(0)) == QStringLiteral("image://theme/icon-cover-pause"));
    CHECK(QMetaObject::invokeMethod(playbackActions.at(0), "triggered"));
    CHECK(!window->property("playing").toBool());
    CHECK(icon(playbackActions.at(0)) == QStringLiteral("image://theme/icon-cover-play"));
    CHECK(window->property("nextCalls").toInt() == 0);
    CHECK(QMetaObject::invokeMethod(playbackActions.at(1), "triggered"));
    CHECK(window->property("nextCalls").toInt() == 1);
    CHECK(window->setProperty("hasTrack", false));
    CHECK(idle->property("enabled").toBool());
    CHECK(!playback->property("enabled").toBool());
    std::puts("Cover actions follow the current track and playback state");
    return 0;
}

int indexedDurationKeepsMilliseconds()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    CHECK(window->setProperty("sourceLoaded", true));
    QVariantMap info{{QStringLiteral("duration"), 25}, {QStringLiteral("indexedDurationMs"), 24988}};
    CHECK(window->setProperty("nowPlaying", info));
    CHECK(window->property("duration").toInt() == 24988);
    info[QStringLiteral("indexedDurationMs")] = 230;
    info[QStringLiteral("duration")] = 0;
    CHECK(window->setProperty("nowPlaying", info));
    CHECK(window->property("duration").toInt() == 230);
    CHECK(window->setProperty("nowPlaying", QVariantMap{{QStringLiteral("duration"), 2}}));
    CHECK(window->property("duration").toInt() == 2000);
    return 0;
}

int sourceSwitchedOffSkipsItsQueueEntries()
{
    QueueLibraryStub library;
    library.busy = false; // the index is complete: unavailable entries are skipped, not waited for
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    auto entry = [](const char *source, const char *path) {
        return QVariantMap{{QStringLiteral("source"), QString::fromLatin1(source)}, {QStringLiteral("path"), QString::fromLatin1(path)}};
    };
    const QVariantList refs{entry("A", "a.mp3"), entry("B", "b.mp3"), entry("A", "c.mp3")};
    library.offSources.insert(QStringLiteral("B"));
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 0));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));

    // Next skips the entry of the source that is off, without an error dialog or a load attempt.
    CHECK(QMetaObject::invokeMethod(window.data(), "next"));
    CHECK(window->property("queueIndex").toInt() == 2);
    CHECK(library.attempts == (QStringList() << "c.mp3"));
    // Previous skips it too.
    library.attempts.clear();
    CHECK(QMetaObject::invokeMethod(window.data(), "previous"));
    CHECK(window->property("queueIndex").toInt() == 0);
    CHECK(library.attempts == (QStringList() << "a.mp3"));
    // Choosing the entry directly moves on to the next playable one.
    library.attempts.clear();
    CHECK(QMetaObject::invokeMethod(window.data(), "jumpTo", Q_ARG(QVariant, 1)));
    CHECK(window->property("queueIndex").toInt() == 2);
    CHECK(library.attempts == (QStringList() << "c.mp3"));

    // Switching off the source of the track that is loaded keeps showing that track (it plays on; only later entries skip it).
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(window->setProperty("sourceLoaded", true));
    library.offSources.insert(QStringLiteral("A"));
    library.busy = false;
    emit library.scanChanged();
    CHECK(window->property("nowPlaying").value<QVariantMap>().value(QStringLiteral("title")).toString() == QStringLiteral("c.mp3"));
    CHECK(window->property("queueIndex").toInt() == 2);
    std::puts("Entries of a source that is off are skipped; the loaded track stays shown");
    return 0;
}

// Entries of switched-off sources are hidden from the queue but stay stored; the shown rows map back to stored entries.
namespace {
QVariantMap queueEntry(const char *source, const char *path)
{
    return QVariantMap{{QStringLiteral("source"), QString::fromLatin1(source)}, {QStringLiteral("path"), QString::fromLatin1(path)}};
}
QStringList shownPaths(QObject *window)
{
    QStringList result;
    auto *model = qobject_cast<QAbstractItemModel *>(window->property("visibleQueue").value<QObject *>());
    const int role = model ? model->roleNames().key("path", -1) : -1;
    for (int row = 0; model && row < model->rowCount(); ++row) result.append(model->index(row, 0).data(role).toString());
    return result;
}
QStringList storedPaths(QObject *window)
{
    QStringList result;
    auto *model = qobject_cast<QAbstractItemModel *>(window->property("queueModel").value<QObject *>());
    const int role = model ? model->roleNames().key("path", -1) : -1;
    for (int row = 0; model && row < model->rowCount(); ++row) result.append(model->index(row, 0).data(role).toString());
    return result;
}
}

int switchedOffEntriesAreHiddenAndMappedBack()
{
    QueueLibraryStub library;
    library.busy = false;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    if (!window) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(window);
    const QVariantList refs{queueEntry("A", "a1"), queueEntry("B", "b1"), queueEntry("A", "a2"), queueEntry("B", "b2"), queueEntry("A", "a3")};
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 0));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(window->property("queueCount").toInt() == 5);

    library.switchedOffSources.insert(QStringLiteral("B"));
    emit library.sourcesChanged();
    CHECK(window->property("queueCount").toInt() == 3);
    CHECK((shownPaths(window.data()) == QStringList{"a1", "a2", "a3"}));
    CHECK((storedPaths(window.data()) == QStringList{"a1", "b1", "a2", "b2", "a3"}));
    CHECK(window->property("hasNext").toBool());

    // Reorder and remove by shown row with hidden entries in between: a1 moves behind a3, then a3 goes.
    CHECK(QMetaObject::invokeMethod(window.data(), "moveVisible", Q_ARG(QVariant, 0), Q_ARG(QVariant, 2)));
    CHECK((shownPaths(window.data()) == QStringList{"a2", "a3", "a1"}));
    CHECK((storedPaths(window.data()) == QStringList{"b1", "a2", "b2", "a3", "a1"}));
    CHECK(window->property("queueIndex").toInt() == 4); // the current entry (a1) moved with it
    CHECK(QMetaObject::invokeMethod(window.data(), "removeVisible", Q_ARG(QVariant, 1)));
    CHECK((shownPaths(window.data()) == QStringList{"a2", "a1"}));
    CHECK((storedPaths(window.data()) == QStringList{"b1", "a2", "b2", "a1"}));
    CHECK(window->property("queueIndex").toInt() == 3);
    CHECK(!window->property("hasNext").toBool()); // a1 is the last shown entry
    // Play next brings a2 right behind the current entry, ahead of any hidden ones.
    CHECK(QMetaObject::invokeMethod(window.data(), "playNextVisible", Q_ARG(QVariant, 0)));
    CHECK((storedPaths(window.data()) == QStringList{"b1", "b2", "a1", "a2"}));
    CHECK((shownPaths(window.data()) == QStringList{"a1", "a2"}));
    CHECK(window->property("queueIndex").toInt() == 2);
    // Jumping to a shown row plays that entry, not the stored entry with the same number.
    library.attempts.clear();
    CHECK(QMetaObject::invokeMethod(window.data(), "jumpToVisible", Q_ARG(QVariant, 1)));
    CHECK(window->property("queueIndex").toInt() == 3 && library.attempts == QStringList{"a2"});

    // Switching the source back on shows the entries again, at the places they were stored.
    library.switchedOffSources.clear();
    emit library.sourcesChanged();
    CHECK(window->property("queueCount").toInt() == 4);
    CHECK((shownPaths(window.data()) == QStringList{"b1", "b2", "a1", "a2"}));
    CHECK(window->property("queueIndex").toInt() == 3);
    // The stored queue (what is saved) never lost the hidden entries.
    QVariant array;
    CHECK(QMetaObject::invokeMethod(window.data(), "queueArray", Q_RETURN_ARG(QVariant, array)));
    CHECK(array.value<QJSValue>().property(QStringLiteral("length")).toInt() == 4);
    std::puts("Hidden queue entries: counts, reorder, remove, play next and switch-on keep the stored order");
    return 0;
}

int currentEntryOfSwitchedOffSourceMovesOn()
{
    QueueLibraryStub library;
    library.busy = false;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QObject *mpris = window->findChild<QObject *>(QStringLiteral("mpris"));
    CHECK(mpris);
    QObject *metaData = mpris->property("metaData").value<QObject *>();
    CHECK(metaData);
    const QVariantList refs{queueEntry("A", "a1"), queueEntry("B", "b1"), queueEntry("B", "b2"), queueEntry("A", "a2")};
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 1));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(metaData->property("title").toString() == QStringLiteral("b1"));

    // The selection moves to the next available entry; nothing is loaded or started.
    library.switchedOffSources.insert(QStringLiteral("B"));
    emit library.sourcesChanged();
    CHECK(window->property("queueIndex").toInt() == 3);
    CHECK(window->property("playingTitle").toString() == QStringLiteral("a2"));
    CHECK(metaData->property("title").toString() == QStringLiteral("a2"));
    CHECK(library.attempts.isEmpty() && !window->property("sourceLoaded").toBool() && !window->property("playbackFailed").toBool());

    // Nothing available is left: the empty player, no error, and the entries are still stored.
    library.switchedOffSources.insert(QStringLiteral("A"));
    emit library.sourcesChanged();
    CHECK(window->property("queueIndex").toInt() == -1 && !window->property("hasTrack").toBool());
    CHECK(window->property("queueCount").toInt() == 0 && window->property("queueModel").value<QObject *>()->property("count").toInt() == 4);
    CHECK(!window->property("showPlaybackError").toBool() && !window->property("playbackFailed").toBool());
    CHECK(metaData->property("title").toString().isEmpty() && !mpris->property("canPlay").toBool());
    CHECK(mpris->property("playbackStatus").toInt() == 0);
    CHECK(QMetaObject::invokeMethod(window.data(), "togglePlayback"));
    CHECK(QMetaObject::invokeMethod(window.data(), "next"));
    CHECK(library.attempts.isEmpty() && !window->property("showPlaybackError").toBool());
    // Choosing an entry of a switched-off source is not an error either (the entry is hidden; a stale row does nothing).
    CHECK(QMetaObject::invokeMethod(window.data(), "jumpTo", Q_ARG(QVariant, 0)));
    CHECK(window->property("queueIndex").toInt() == -1 && !window->property("showPlaybackError").toBool() && library.attempts.isEmpty());

    // A source switched on again brings the first available entry back as the (paused) current track.
    library.switchedOffSources.remove(QStringLiteral("A"));
    emit library.sourcesChanged();
    CHECK(window->property("queueIndex").toInt() == 0 && window->property("hasTrack").toBool());
    CHECK(window->property("playingTitle").toString() == QStringLiteral("a1") && library.attempts.isEmpty());
    std::puts("A current entry of a switched-off source moves on, or shows the empty player without an error");
    return 0;
}

int playingTrackOfSwitchedOffSourceKeepsPlayingThenMovesOn()
{
    QueueLibraryStub library;
    library.busy = false;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    const QVariantList refs{queueEntry("A", "a1"), queueEntry("B", "b1"), queueEntry("B", "b2"), queueEntry("A", "a2")};
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 1));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(window->setProperty("buffering", true)); // counts as playing
    CHECK(window->property("playing").toBool());

    library.switchedOffSources.insert(QStringLiteral("B"));
    emit library.sourcesChanged();
    CHECK(window->property("queueIndex").toInt() == 1);
    CHECK(window->property("playingTitle").toString() == QStringLiteral("b1"));
    CHECK((shownPaths(window.data()) == QStringList{"a1", "b1", "a2"})); // only the playing entry stays shown
    CHECK(window->property("queueCount").toInt() == 3);
    // When it stops playing it is hidden and the selection moves to the next entry that is available.
    CHECK(window->setProperty("buffering", false));
    CHECK(waitFor([&] { return window->property("queueIndex").toInt() == 3; }, 1000));
    CHECK((shownPaths(window.data()) == QStringList{"a1", "a2"}));
    CHECK(library.attempts.isEmpty());
    std::puts("A playing track of a switched-off source plays on and is hidden once it stops");
    return 0;
}

int restoredCurrentEntryOfSwitchedOffSourceMovesOn()
{
    QueueLibraryStub library;
    library.busy = false;
    library.switchedOffSources.insert(QStringLiteral("B"));
    library.savedQueue = QVariantMap{{QStringLiteral("items"), QVariantList{queueEntry("B", "b1"), queueEntry("B", "b2"), queueEntry("A", "a1")}},
        {QStringLiteral("index"), 0}, {QStringLiteral("position"), 4000}, {QStringLiteral("shuffle"), false}, {QStringLiteral("repeat"), 0}};
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    CHECK(window->property("queueIndex").toInt() == 2 && window->property("playingTitle").toString() == QStringLiteral("a1"));
    CHECK(window->property("restoredPosition").toInt() == 0); // the saved position belonged to the switched-off track
    CHECK(window->property("queueCount").toInt() == 1 && library.attempts.isEmpty());
    std::puts("A restored current entry of a switched-off source moves to the next available one");
    return 0;
}

// The first scan has not published the index yet: only the entries that are switched off are known, so nothing is guessed.
int switchedOffCurrentWaitsForTheIndexWhenNothingIsKnown()
{
    QueueLibraryStub library;
    library.busy = true;
    library.offSources.insert(QStringLiteral("A")); // not in the index yet
    library.switchedOffSources.insert(QStringLiteral("B"));
    library.savedQueue = QVariantMap{{QStringLiteral("items"), QVariantList{queueEntry("B", "b1"), queueEntry("A", "a1")}},
        {QStringLiteral("index"), 0}, {QStringLiteral("position"), 0}, {QStringLiteral("shuffle"), false}, {QStringLiteral("repeat"), 0}};
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    CHECK(window->property("queueIndex").toInt() == 0); // waits: a1 may still turn up
    library.offSources.clear();
    library.busy = false;
    emit library.scanChanged();
    CHECK(window->property("queueIndex").toInt() == 1 && window->property("hasTrack").toBool());
    std::puts("A switched-off current entry waits for the index before the empty player is shown");
    return 0;
}

// The queue page lists only the shown entries, numbers them by row and acts on the stored entry behind a row.
int queuePageListsOnlyShownEntries()
{
    QueueLibraryStub library;
    library.busy = false;
    PageStackStub pageStack;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("pageStack"), &pageStack);
    QQmlComponent appComponent(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(appComponent.create());
    CHECK(window);
    engine.rootContext()->setContextProperty(QStringLiteral("__silica_applicationwindow_instance"), window.data());
    QQmlComponent pageComponent(&engine, QUrl(QStringLiteral("qrc:/qml/QueuePage.qml")));
    QScopedPointer<QObject> page(pageComponent.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(pageComponent.errorString()));
    CHECK(page);
    QQuickWindow quickWindow;
    quickWindow.resize(540, 960);
    auto *pageItem = qobject_cast<QQuickItem *>(page.data());
    pageItem->setParentItem(quickWindow.contentItem());
    pageItem->setSize(QSizeF(540, 960));
    pageItem->setVisible(true);
    const QVariantList refs{queueEntry("A", "a1"), queueEntry("B", "b1"), queueEntry("A", "a2"), queueEntry("B", "b2"), queueEntry("A", "a3")};
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 2));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    library.switchedOffSources.insert(QStringLiteral("B"));
    emit library.sourcesChanged();
    QCoreApplication::processEvents();
    auto *list = page->findChild<QQuickItem *>(QStringLiteral("queueList"));
    CHECK(list);
    CHECK(list->property("count").toInt() == 3);
    // The current entry (stored index 2) is shown row 1; removing shown row 0 removes a1, not b1.
    CHECK((window->property("visibleRows").value<QJSValue>().toVariant().toList() == QVariantList{0, 2, 4}));
    CHECK(QMetaObject::invokeMethod(window.data(), "removeVisible", Q_ARG(QVariant, 0)));
    CHECK(list->property("count").toInt() == 2);
    CHECK((storedPaths(window.data()) == QStringList{"b1", "a2", "b2", "a3"}));
    CHECK(window->property("queueIndex").toInt() == 1);
    std::puts("Queue page lists only the shown entries");
    return 0;
}

// The drop indicator must read the ListView by its id; an unresolved name left the bar visible on every row.
int dropIndicatorReadsTheListView()
{
    for (const QString &name : {QStringLiteral("QueuePage"), QStringLiteral("PlaylistPage")}) {
        QFile file(QStringLiteral(":/qml/%1.qml").arg(name));
        CHECK(file.open(QIODevice::ReadOnly));
        const QString source = QString::fromUtf8(file.readAll());
        CHECK(source.contains(QStringLiteral("visible: listView.reorderTarget === index")));
        CHECK(!source.contains(QStringLiteral(" list.reorderTarget")));
    }
    std::puts("Drop indicator is bound to the ListView id on the queue and playlist pages");
    return 0;
}

// While the read-ahead refills, the app keeps reporting Playing (also over MPRIS) and shows the buffering text with the
// progress; pausing during buffering stops it, and the poll ends buffering when the reserve is there.
int bufferingKeepsPlayingState()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QObject *mpris = window->findChild<QObject *>(QStringLiteral("mpris"));
    CHECK(mpris);
    QVariantList refs;
    refs.append(QVariantMap{{QStringLiteral("path"), QStringLiteral("a.mp3")}});
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    CHECK(window->setProperty("queueIndex", 0));
    CHECK(QMetaObject::invokeMethod(window.data(), "prepareCurrent", Q_ARG(QVariant, 0)));
    CHECK(!window->property("playing").toBool());
    CHECK(mpris->property("playbackStatus").toInt() == 2); // Paused
    CHECK(window->setProperty("buffering", true));
    CHECK(window->setProperty("bufferProgress", 0.4));
    CHECK(window->property("playing").toBool());
    CHECK(mpris->property("playbackStatus").toInt() == 1); // Playing
    CHECK(window->property("bufferingText").toString().contains(QStringLiteral("40")));
    CHECK(QMetaObject::invokeMethod(window.data(), "stopPlayback"));
    CHECK(!window->property("buffering").toBool());
    CHECK(library.streamStops == 1); // Stop cancels the download
    // A local track never shows Buffering, whatever the (stale) stream state says.
    library.stream = QVariantMap{{QStringLiteral("active"), true}, {QStringLiteral("underrun"), true}, {QStringLiteral("ahead"), 0}, {QStringLiteral("reserve"), 1000}};
    CHECK(window->setProperty("sourceLoaded", true));
    CHECK(window->setProperty("buffering", true));
    CHECK(QMetaObject::invokeMethod(window.data(), "pollBuffer"));
    CHECK(!window->property("buffering").toBool());
    // Starting a local track cancels the previous remote download.
    CHECK(QMetaObject::invokeMethod(window.data(), "startCurrent", Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
    CHECK(library.streamStops == 2);
    std::puts("Buffering keeps the Playing state and shows the progress text");
    return 0;
}

int playlistSelectionUsesVisibleOrderAndExactTrackRefs()
{
    QQmlEngine engine;
    for (const QString &page : {QStringLiteral("LibraryPage"), QStringLiteral("AlbumsPage"), QStringLiteral("TracksPage"), QStringLiteral("PlaylistPage")}) {
        QQmlComponent listPage(&engine, QUrl(QStringLiteral("qrc:/qml/%1.qml").arg(page)));
        if (listPage.isError()) std::fprintf(stderr, "%s\n", qPrintable(listPage.errorString()));
        CHECK(listPage.isReady());
    }
    QQmlComponent component(&engine);
    component.setData(R"qml(
        import QtQuick 2.0
        PlaylistSelection {
            property var first: ({ source: "A", path: "/same" })
            property var second: ({ source: "B", path: "/same" })
            property var third: ({ source: "A", path: "/third" })
            property var submitted: []
            rows: [[first, second], [third, first], [second]]
            itemsForRow: function(row) { return row }
            onAddRequested: submitted = items
            function selectOutOfOrder() {
                active = true
                toggle(2)
                toggle(1)
                toggle(0)
                toggle(2)
            }
            function replaceRows() { rows = [[third], [second]] }
        }
    )qml", QUrl(QStringLiteral("qrc:/qml/PlaylistSelectionTest.qml")));
    QScopedPointer<QObject> selection(component.create());
    if (!selection) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(selection);
    CHECK(QMetaObject::invokeMethod(selection.data(), "selectOutOfOrder"));
    CHECK(selection->property("count").toInt() == 2);
    CHECK(QMetaObject::invokeMethod(selection.data(), "addSelection"));
    CHECK(!selection->property("active").toBool());
    CHECK(selection->property("count").toInt() == 0);
    const QVariantList submitted = selection->property("submitted").value<QJSValue>().toVariant().toList();
    CHECK(submitted.size() == 3);
    CHECK(submitted.at(0).toMap().value("source").toString() == "A");
    CHECK(submitted.at(1).toMap().value("source").toString() == "B");
    CHECK(submitted.at(2).toMap().value("path").toString() == "/third");
    CHECK(QMetaObject::invokeMethod(selection.data(), "selectOutOfOrder"));
    CHECK(QMetaObject::invokeMethod(selection.data(), "replaceRows"));
    CHECK(!selection->property("active").toBool());
    CHECK(selection->property("count").toInt() == 0);
    std::puts("Playlist selection preserves visible order, dedupes exact track refs and resets on model changes");
    return 0;
}

int libraryPageSearchKeepsEditorFocus()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/LibraryPage.qml")));
    QScopedPointer<QObject> page(component.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(page);
    QQuickWindow window;
    window.resize(540, 960);
    auto *pageItem = qobject_cast<QQuickItem *>(page.data());
    pageItem->setParentItem(window.contentItem());
    pageItem->setSize(QSizeF(540, 960));
    QCoreApplication::processEvents();
    QPointer<QQuickItem> field = page->findChild<QQuickItem *>(QStringLiteral("librarySearch"));
    CHECK(field);
    QPointer<QQuickItem> editor = field->findChild<QQuickItem *>(QStringLiteral("textEditor"));
    CHECK(editor);
    editor->forceActiveFocus();
    CHECK(window.activeFocusItem() == editor);
    const auto type = [&](int key, const QString &text) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
        QCoreApplication::sendEvent(&window, &press);
        QCoreApplication::processEvents();
    };
    const auto rows = [&] { return page->property("rows").value<QJSValue>().toVariant().toList().size(); };
    for (const auto &step : QList<QPair<int, QString>>{{Qt::Key_S, "s"}, {Qt::Key_A, "a"}, {Qt::Key_X, "x"}}) {
        type(step.first, step.second);
        CHECK(field && editor && window.activeFocusItem() == editor);
    }
    CHECK(field->property("text").toString() == "sax" && rows() == 0);
    type(Qt::Key_Backspace, QString());
    CHECK(field->property("text").toString() == "sa" && rows() == 1);
    library.searchArtist = QStringLiteral("Different artist");
    emit library.libraryChanged();
    CHECK(rows() == 0 && field && editor && window.activeFocusItem() == editor);
    auto *clearButton = field->property("rightItem").value<QQuickItem *>();
    void *mouseEvent = nullptr; // SearchField’s clear handler does not read the mouse event.
    CHECK(clearButton && QMetaObject::invokeMethod(clearButton, "clicked", QGenericArgument("QQuickMouseEvent*", &mouseEvent)));
    CHECK(field->property("text").toString().isEmpty() && rows() == 1 && window.activeFocusItem() == editor);
    CHECK(field->setProperty("focus", false)); // the Enter key dismisses focus
    emit library.libraryChanged();
    CHECK(window.activeFocusItem() != editor);
    editor->forceActiveFocus();
    CHECK(page->setProperty("tab", 2));
    CHECK(page->setProperty("tab", 0));
    CHECK(field && editor && window.activeFocusItem() != editor);
    std::puts("LibraryPage search editor survives matches, no matches, backspace, clear and refresh");
    return 0;
}

int libraryPageMenuIsAboveTheTabs()
{
    QueueLibraryStub library;
    library.manyArtists = 2000;
    PageStackStub pageStack;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("pageStack"), &pageStack);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/LibraryPage.qml")));
    QScopedPointer<QObject> page(component.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(page);
    QQuickWindow window;
    window.resize(540, 960);
    auto *pageItem = qobject_cast<QQuickItem *>(page.data());
    pageItem->setParentItem(window.contentItem());
    pageItem->setSize(QSizeF(540, 960));
    QCoreApplication::processEvents();
    auto *header = page->findChild<QQuickItem *>(QStringLiteral("libraryBrowseHeader"));
    auto *menu = page->findChild<QQuickItem *>(QStringLiteral("libraryMenu"));
    auto *list = page->findChild<QQuickItem *>(QStringLiteral("libraryList"));
    auto *outer = page->findChild<QQuickItem *>(QStringLiteral("libraryOuter"));
    CHECK(header && menu && list && outer);
    // The menu's flickable is the page-level one and contains both the tabs/search header and the list; the list is not it.
    auto *menuFlickable = menu->property("flickable").value<QQuickItem *>();
    CHECK(menuFlickable == outer && menuFlickable != list);
    const auto isAncestor = [](QQuickItem *ancestor, QQuickItem *item) {
        for (QQuickItem *i = item; i; i = i->parentItem()) { if (i == ancestor) return true; }
        return false;
    };
    CHECK(isAncestor(menuFlickable, header) && isAncestor(menuFlickable, list));
    CHECK(isAncestor(menuFlickable, menu));
    CHECK(!isAncestor(list, header) && !isAncestor(list, menu));
    CHECK(outer->property("contentHeight").toReal() == outer->height());
    // The menu sits above the header, not inside the list area.
    CHECK(menu->mapToItem(pageItem, QPointF(0, menu->height())).y() <= header->mapToItem(pageItem, QPointF()).y());

    // Scroll the list far down; the menu items are still there and work.
    CHECK(list->property("count").toInt() == 2000);
    CHECK(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 1900), Q_ARG(int, 0)));
    QCoreApplication::processEvents();
    CHECK(list->property("contentY").toReal() > 10000);
    CHECK(outer->property("contentY").toReal() < 1);
    QObject *sources = nullptr, *settings = nullptr;
    for (QObject *item : menu->findChildren<QObject *>()) {
        if (!QByteArray(item->metaObject()->className()).startsWith("MenuItem")) continue;
        if (item->property("text").toString() == "Sources") sources = item;
        if (item->property("text").toString() == "Settings") settings = item;
    }
    CHECK(sources && settings); // (their visibility follows the pulled state of the menu, so it is not checked here)
    CHECK(QMetaObject::invokeMethod(sources, "clicked"));
    CHECK(pageStack.lastPage.endsWith("SourcesPage.qml"));
    CHECK(QMetaObject::invokeMethod(settings, "clicked"));
    CHECK(pageStack.lastPage.endsWith("PlaybackPreferences.qml"));

    // Tapping the active tab scrolls the list to the top; the search editor stays the same item while typing.
    CHECK(QMetaObject::invokeMethod(page.data(), "selectTab", Q_ARG(QVariant, 0))); // already the open tab
    QCoreApplication::processEvents();
    CHECK(list->property("contentY").toReal() < 1 && page->property("tab").toInt() == 0);
    QPointer<QQuickItem> field = page->findChild<QQuickItem *>(QStringLiteral("librarySearch"));
    CHECK(field && isAncestor(menuFlickable, field));
    QPointer<QQuickItem> editor = field->findChild<QQuickItem *>(QStringLiteral("textEditor"));
    CHECK(editor);
    editor->forceActiveFocus();
    for (const auto &step : QList<QPair<int, QString>>{{Qt::Key_A, "a"}, {Qt::Key_R, "r"}, {Qt::Key_T, "t"}}) {
        QKeyEvent press(QEvent::KeyPress, step.first, Qt::NoModifier, step.second);
        QCoreApplication::sendEvent(&window, &press);
        QCoreApplication::processEvents();
        CHECK(field && editor && window.activeFocusItem() == editor);
    }
    CHECK(field->property("text").toString() == "art");
    CHECK(QMetaObject::invokeMethod(page.data(), "selectTab", Q_ARG(QVariant, 1)));
    CHECK(page->property("tab").toInt() == 1 && field && editor);
    std::puts("LibraryPage pull-down menu is page-level, above the tabs, and works while the list is scrolled far down");
    return 0;
}

int libraryPageOpensAlbumWithItsLabel()
{
    QueueLibraryStub library;
    PageStackStub pageStack;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("pageStack"), &pageStack);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/LibraryPage.qml")));
    QScopedPointer<QObject> page(component.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(page);
    // Album summaries carry "label", not "title".
    const QVariantMap album{{QStringLiteral("albumKey"), QStringLiteral("k")}, {QStringLiteral("label"), QStringLiteral("Some album")},
                            {QStringLiteral("artistLabel"), QStringLiteral("Some artist")}};
    CHECK(QMetaObject::invokeMethod(page.data(), "openAlbum", Q_ARG(QVariant, album)));
    CHECK(pageStack.lastProperties.value(QStringLiteral("albumLabel")).toString() == "Some album");
    CHECK(pageStack.lastProperties.value(QStringLiteral("albumKey")).toString() == "k");
    CHECK(pageStack.lastProperties.value(QStringLiteral("artistLabel")).toString() == "Some artist");
    std::puts("LibraryPage opens an album with its label");
    return 0;
}

// The saved queue is restored at once; Play before the library index is ready waits for it instead of skipping the track.
int queueRestoresBeforeTheIndexIsReady()
{
    QueueLibraryStub library;
    library.offSources.insert(QStringLiteral("A")); // "A" tracks are not in the index yet
    library.savedQueue = QVariantMap{{QStringLiteral("items"), QVariantList{
            QVariantMap{{QStringLiteral("source"), QStringLiteral("A")}, {QStringLiteral("path"), QStringLiteral("a.mp3")}, {QStringLiteral("title"), QStringLiteral("Saved title")}},
            QVariantMap{{QStringLiteral("source"), QString()}, {QStringLiteral("path"), QStringLiteral("b.mp3")}}}},
        {QStringLiteral("index"), 0}, {QStringLiteral("position"), 4000}, {QStringLiteral("shuffle"), false}, {QStringLiteral("repeat"), 0}};
    library.mediaUrls.insert(QStringLiteral("a.mp3"), QUrl(QStringLiteral("file:///nonexistent/a.mp3")));
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    if (!window) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(window);
    CHECK(library.busy);
    CHECK(window->property("queueCount").toInt() == 2); // restored while the scan is still running
    CHECK(window->property("queueIndex").toInt() == 0);
    CHECK(window->property("playingTitle").toString() == QStringLiteral("Saved title"));
    CHECK(window->property("restoredPosition").toInt() == 4000);
    // Play now: the track is not in the index yet, so nothing is skipped or tried.
    CHECK(QMetaObject::invokeMethod(window.data(), "togglePlayback"));
    CHECK(window->property("queueIndex").toInt() == 0 && library.attempts.isEmpty() && !window->property("playbackFailed").toBool());
    // The index arrives with the track.
    library.offSources.clear();
    library.busy = false;
    emit library.scanChanged();
    CHECK(library.attempts == QStringList{QStringLiteral("a.mp3")});
    CHECK(window->property("queueIndex").toInt() == 0);
    const auto nowPlayingSource = [&] {
        return window->property("nowPlaying").toMap().value(QStringLiteral("source")).toString();
    };
    library.sourceLabels.insert(QStringLiteral("A"), QStringLiteral("A · Alternative address"));
    emit library.sourceAddressChanged(QStringLiteral("B"));
    CHECK(nowPlayingSource().isEmpty());
    emit library.sourceAddressChanged(QStringLiteral("A"));
    CHECK(nowPlayingSource() == QStringLiteral("A · Alternative address"));
    library.sourceLabels.insert(QStringLiteral("A"), QStringLiteral("A"));
    emit library.sourceAddressChanged(QStringLiteral("A"));
    CHECK(nowPlayingSource() == QStringLiteral("A"));
    CHECK(library.attempts == QStringList{QStringLiteral("a.mp3")}); // no reload or restart
    std::puts("Saved queue is restored before the index is ready and Play waits for the index");
    return 0;
}

// Large queues: one bulk append, a cached array that follows every change, and small position-only saves.
int largeQueueStaysCheap()
{
    QueueLibraryStub library;
    library.busy = false;
    for (int i = 0; i < 5000; ++i)
        library.everyItem.append(QVariantMap{{QStringLiteral("path"), QStringLiteral("t%1.mp3").arg(i)}, {QStringLiteral("title"), QStringLiteral("T%1").arg(i)}});
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    CHECK(window);
    QVariant all;
    CHECK(QMetaObject::invokeMethod(window.data(), "allLibraryItems", Q_RETURN_ARG(QVariant, all)));
    CHECK(all.value<QJSValue>().property(QStringLiteral("length")).toInt() == 5000);
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, all)));
    CHECK(window->property("queueCount").toInt() == 5000);
    auto arrayLength = [&] {
        QVariant array;
        CHECK(QMetaObject::invokeMethod(window.data(), "queueArray", Q_RETURN_ARG(QVariant, array)));
        return array.value<QJSValue>().property(QStringLiteral("length")).toInt();
    };
    CHECK(arrayLength() == 5000);
    CHECK(QMetaObject::invokeMethod(window.data(), "removeAt", Q_ARG(QVariant, 10)));
    CHECK(arrayLength() == 4999); // the cache follows a removal
    CHECK(QMetaObject::invokeMethod(window.data(), "moveItem", Q_ARG(QVariant, 0), Q_ARG(QVariant, 5)));
    CHECK(arrayLength() == 4999);
    const QVariant extra = QVariantList{QVariantMap{{QStringLiteral("path"), QStringLiteral("extra.mp3")}}};
    CHECK(QMetaObject::invokeMethod(window.data(), "addToQueue", Q_ARG(QVariant, extra)));
    CHECK(arrayLength() == 5000 && window->property("queueCount").toInt() == 5000);
    // The first save writes the list, a second one with no change writes only the position.
    CHECK(window->setProperty("restored", true));
    CHECK(QMetaObject::invokeMethod(window.data(), "saveNow"));
    CHECK(library.queueSaves == 1 && library.positionSaves == 0);
    CHECK(QMetaObject::invokeMethod(window.data(), "saveNow"));
    CHECK(library.queueSaves == 1 && library.positionSaves == 1);
    CHECK(QMetaObject::invokeMethod(window.data(), "removeAt", Q_ARG(QVariant, 3)));
    CHECK(QMetaObject::invokeMethod(window.data(), "saveNow"));
    CHECK(library.queueSaves == 2);
    std::puts("Large queue: bulk fill, cached array and position-only saves");
    return 0;
}

// The Now playing info box: a gap between the source and details lines, equal padding on all sides, and the bitrate being
// played (the file's for the original, the target for Data saver, nothing when unknown).
int nowPlayingInfoBoxShowsBitrateAndSpacing()
{
    QueueLibraryStub library;
    PageStackStub pageStack;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("pageStack"), &pageStack);
    QQmlComponent appComponent(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(appComponent.create());
    CHECK(window);
    engine.rootContext()->setContextProperty(QStringLiteral("__silica_applicationwindow_instance"), window.data());
    QQmlComponent pageComponent(&engine, QUrl(QStringLiteral("qrc:/qml/PlayerPage.qml")));
    QScopedPointer<QObject> page(pageComponent.create());
    if (!page) std::fprintf(stderr, "%s\n", qPrintable(pageComponent.errorString()));
    CHECK(page);
    QQuickItem *column = page->findChild<QQuickItem *>(QStringLiteral("playbackInfo"));
    QQuickItem *box = page->findChild<QQuickItem *>(QStringLiteral("playbackInfoBox"));
    QQuickItem *details = page->findChild<QQuickItem *>(QStringLiteral("playbackInfoDetails"));
    auto *transport = page->findChild<QQuickItem *>(QStringLiteral("transport"));
    auto *flickable = page->findChild<QQuickItem *>(QStringLiteral("playerFlickable"));
    auto *lyrics = page->findChild<QQuickItem *>(QStringLiteral("playerLyrics"));
    CHECK(column && box && details && transport && flickable && lyrics);
    const auto show = [&](const QString &format, int bitrateBps, int transcodeKbps, const QString &label) {
        window->setProperty("transcodeKbps", transcodeKbps);
        window->setProperty("transcodeLabel", label);
        window->setProperty("nowPlaying", QVariantMap{{QStringLiteral("title"), QStringLiteral("t")}, {QStringLiteral("source"), QStringLiteral("SFTP · Server")},
                                                      {QStringLiteral("format"), format}, {QStringLiteral("bitrate"), bitrateBps}});
        return details->property("text").toString();
    };
    const QString thousands = QStringLiteral("1") + QLocale().groupSeparator() + QStringLiteral("411");
    CHECK(show(QStringLiteral("MP3"), 320000, 0, QString()) == QStringLiteral("MP3 · 320 kbps"));
    CHECK(show(QStringLiteral("FLAC"), 1411200, 0, QString()) == QStringLiteral("FLAC · ") + thousands + QStringLiteral(" kbps"));
    CHECK(show(QStringLiteral("MP3"), 0, 0, QString()) == QStringLiteral("MP3"));
    CHECK(show(QStringLiteral("MP3"), 320000, 96, QStringLiteral("Opus 96 kbps · Data saver")) == QStringLiteral("Opus 96 kbps · Data saver"));
    CHECK(show(QStringLiteral("MP3"), 128000, 0, QStringLiteral("MP3 · Original, already small")) == QStringLiteral("MP3 · Original, already small · 128 kbps"));
    window->setProperty("shuffle", true);
    CHECK(show(QStringLiteral("OGG"), 0, 0, QString()) == QStringLiteral("OGG · Shuffle"));
    CHECK(show(QStringLiteral("OGG"), 192000, 0, QString()) == QStringLiteral("OGG · 192 kbps · Shuffle"));
    QQuickWindow quickWindow;
    quickWindow.resize(540, 960);
    auto *pageItem = qobject_cast<QQuickItem *>(page.data());
    pageItem->setParentItem(quickWindow.contentItem());
    pageItem->setSize(QSizeF(540, 960));
    pageItem->setVisible(true); // a Silica Page is only visible while it is on the page stack
    QCoreApplication::processEvents();
    // The headless window never polishes, so the Column does not position its children here: the declared relations are
    // checked instead. Both lines show, a paddingSmall apart, and the box adds a paddingMedium on every side.
    QQmlComponent themeComponent(&engine);
    themeComponent.setData("import QtQuick 2.0\nimport Sailfish.Silica 1.0\nQtObject { property real small: Theme.paddingSmall; property real medium: Theme.paddingMedium }",
                           QUrl(QStringLiteral("qrc:/qml/ThemeProbe.qml")));
    QScopedPointer<QObject> theme(themeComponent.create());
    CHECK(theme && theme->property("small").toReal() > 0 && theme->property("medium").toReal() > 0);
    QQuickItem *source = column->childItems().at(0);
    CHECK(source->isVisible() && details->isVisible());
    CHECK(qFuzzyCompare(column->property("spacing").toReal(), theme->property("small").toReal()));
    CHECK(qFuzzyCompare(column->x(), theme->property("medium").toReal()) && qFuzzyCompare(column->y(), theme->property("medium").toReal()));
    CHECK(qFuzzyCompare(box->width(), column->width() + 2 * column->x()));
    CHECK(qFuzzyCompare(box->height(), column->height() + 2 * theme->property("medium").toReal()));
    const qreal medium = theme->property("medium").toReal();
    const auto cardGap = [&] { return box->y() - (transport->y() + transport->height()); };
    CHECK(qFuzzyCompare(cardGap(), medium));
    const qreal artworkBudgetWithCard = page->property("portraitArtworkHeight").toReal();
    const qreal cardHeight = box->height();
    window->setProperty("shuffle", false);
    window->setProperty("nowPlaying", QVariantMap{{QStringLiteral("title"), QStringLiteral("t")}});
    CHECK(!box->isVisible());
    CHECK(qAbs(page->property("portraitArtworkHeight").toReal() - artworkBudgetWithCard - cardHeight - medium) < 0.01);

    show(QStringLiteral("MP3"), 320000, 0, QString());
    quickWindow.resize(340, 240);
    pageItem->setSize(QSizeF(340, 240));
    const auto shortLayoutCanScrollToCard = [&] {
        return box->isVisible() && qFuzzyCompare(cardGap(), medium)
            && box->y() + box->height() > flickable->height()
            && flickable->property("contentHeight").toReal() >= box->y() + box->height();
    };
    CHECK(shortLayoutCanScrollToCard());
    CHECK(library.setProperty("nowPlayingLyrics", true));
    CHECK(lyrics->setProperty("result", QVariantMap{{"found", true}, {"origin", "embedded"}, {"plain", "A lyric"}}));
    CHECK(lyrics->isVisible() && !lyrics->property("sourceText").toString().isEmpty());
    CHECK(shortLayoutCanScrollToCard());
    std::puts("Now playing info box: transport gap, smaller layouts with artwork or lyrics, and played bitrate");
    return 0;
}

int downloadTrackMenuCapturesAvailableReference()
{
    QueueLibraryStub library;
    PageStackStub pageStack;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("pageStack"), &pageStack);
    QQmlComponent menuComponent(&engine, QUrl(QStringLiteral("qrc:/qml/DownloadTrackMenuItem.qml")));
    QScopedPointer<QObject> action(menuComponent.create());
    if (!action) std::fprintf(stderr, "%s\n", qPrintable(menuComponent.errorString()));
    CHECK(action);
    CHECK(!action->property("visible").toBool());
    CHECK(action->setProperty("trackSource", "fixture"));
    CHECK(action->setProperty("trackPath", "/test/original.flac"));
    CHECK(action->property("visible").toBool());
    library.switchedOffSources.insert(QStringLiteral("fixture"));
    emit library.sourcesChanged();
    CHECK(!action->property("visible").toBool());
    CHECK(QMetaObject::invokeMethod(action.data(), "clicked"));
    CHECK(pageStack.lastPage.isEmpty());
    library.switchedOffSources.clear();
    emit library.sourcesChanged();
    CHECK(action->property("visible").toBool());
    library.downloading = true;
    emit library.downloadChanged();
    CHECK(!action->property("enabled").toBool());
    CHECK(QMetaObject::invokeMethod(action.data(), "clicked"));
    CHECK(pageStack.lastPage.isEmpty());
    library.downloading = false;
    emit library.downloadChanged();
    CHECK(QMetaObject::invokeMethod(action.data(), "clicked"));
    CHECK(pageStack.lastPage.endsWith("DownloadTrackPage.qml"));
    CHECK(pageStack.lastProperties.value("trackSource").toString() == "fixture");
    CHECK(pageStack.lastProperties.value("trackPath").toString() == "/test/original.flac");
    library.downloadChoices = QVariantMap{{"originalLabel", "Original (FLAC, 1,411 kbps)"}, {"originalFileName", "original.flac"},
                                          {"mp3", false}, {"mp3Label", ""}, {"mp3FileName", ""}, {"checking", true}};
    QQmlComponent pickerComponent(&engine, QUrl(pageStack.lastPage));
    QQmlContext pickerContext(engine.rootContext());
    QScopedPointer<QObject> picker(pickerComponent.beginCreate(&pickerContext));
    if (!picker) std::fprintf(stderr, "%s\n", qPrintable(pickerComponent.errorString()));
    CHECK(picker && picker->setProperty("trackSource", "fixture") && picker->setProperty("trackPath", "/test/original.flac"));
    pickerComponent.completeCreate();
    CHECK(!picker->property("started").toBool());
    // The server check starts when the picker opens; only a server that can convert shows the format choice.
    CHECK(library.mp3Checks == 1);
    qobject_cast<QQuickItem *>(picker.data())->setVisible(true); // a Silica Page is only visible while it is on the page stack
    QObject *format = nullptr;
    format = picker->findChild<QObject *>("formatChoice");
    CHECK(format && !format->property("visible").toBool() && !picker->property("asMp3").toBool());
    library.downloadChoices = QVariantMap{{"originalLabel", "Original (FLAC, 1,411 kbps)"}, {"originalFileName", "original.flac"},
                                          {"mp3", true}, {"mp3Label", "MP3 (320 kbps)"}, {"mp3FileName", "original.mp3"}, {"checking", false}};
    emit library.downloadOptionsChanged("fixture");
    CHECK(format->property("visible").toBool() && !picker->property("asMp3").toBool());
    CHECK(picker->property("fileName").toString() == "original.flac");
    CHECK(format->setProperty("currentIndex", 1) && picker->property("asMp3").toBool());
    CHECK(picker->property("fileName").toString() == "original.mp3");
    library.downloadChoices.insert("mp3", false); // the server went away: back to the original only
    emit library.downloadOptionsChanged("fixture");
    CHECK(!picker->property("asMp3").toBool() && picker->property("fileName").toString() == "original.flac");
    std::puts("Download menu: enabled reference only, copied into destination picker, no write on open");
    return 0;
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--download-track"))) return downloadTrackMenuCapturesAvailableReference();
    QueueQmlTest test;
    return downloadTrackMenuCapturesAvailableReference() || test.removeAtUpdatesRowsAndCount() || skipsUnplayableTracksWithoutRepeating()
        || mprisFollowsAndControlsPlayback() || stopAndSingleTrackNext() || naturalEndRepeatsOrStops()
        || lyricsViewCentresPlainAndSyncedLyrics()
        || sourceSwitchedOffSkipsItsQueueEntries() || switchedOffEntriesAreHiddenAndMappedBack() || currentEntryOfSwitchedOffSourceMovesOn()
        || playingTrackOfSwitchedOffSourceKeepsPlayingThenMovesOn() || restoredCurrentEntryOfSwitchedOffSourceMovesOn()
        || switchedOffCurrentWaitsForTheIndexWhenNothingIsKnown() || queuePageListsOnlyShownEntries() || coverActionsFollowPlayback() || albumCoverShowsNoteUntilArtIsReady()
        || sftpHostKeyReviewUsesTestedEndpoint() || dropIndicatorReadsTheListView() || bufferingKeepsPlayingState() || indexedDurationKeepsMilliseconds()
        || playlistSelectionUsesVisibleOrderAndExactTrackRefs() || libraryPageSearchKeepsEditorFocus()
        || libraryPageOpensAlbumWithItsLabel() || libraryPageMenuIsAboveTheTabs()
        || failureStreakStopsSkipping()
        || queueRestoresBeforeTheIndexIsReady()
        || largeQueueStaysCheap()
        || nowPlayingInfoBoxShowsBitrateAndSpacing();
}

#include "tst_queueqml.moc"
