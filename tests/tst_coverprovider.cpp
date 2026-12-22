#include "coverprovider.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); return 1; \
} } while (false)

int main(int argc, char **argv)
{
    QTemporaryDir temp;
    CHECK(temp.isValid());
    qputenv("XDG_CACHE_HOME", (temp.path() + "/cache").toUtf8());
    qputenv("XDG_CONFIG_HOME", (temp.path() + "/config").toUtf8());
    QCoreApplication app(argc, argv);

    const QString trackPath = temp.path() + "/track.mp3";
    QFile track(trackPath);
    CHECK(track.open(QIODevice::WriteOnly));
    track.close();
    const auto coverId = [&] { return CoverProvider::makeId({}, trackPath, "Artist", "Album"); };
    CoverProvider provider;
    QSize size;
    const QString missingId = coverId();
    CHECK(provider.requestImage(missingId, &size, {}).pixel(0, 0) == qRgba(0, 0, 0, 0));
    CHECK(size == QSize(1, 1));

    QImage sidecar(48, 32, QImage::Format_RGB32);
    sidecar.fill(Qt::red);
    const QString sidecarPath = temp.path() + "/Front.jpg";
    CHECK(sidecar.save(sidecarPath));
    provider.requestImage(missingId, &size, {});
    CHECK(size == QSize(1, 1));

    CoverProvider::retryMissingCovers();
    CHECK(coverId() != missingId);
    CHECK(qRed(provider.requestImage(coverId(), &size, {}).pixel(0, 0)) > 240);
    CHECK(size == sidecar.size());
    CHECK(QFile::remove(sidecarPath));
    CHECK(provider.requestImage(coverId(), nullptr, {}).size() == sidecar.size());

    // A merged album takes its cover from any of its folders: folder artwork anywhere, then a picture embedded in any track.
    {
        const auto write = [&](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(path).path());
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        const auto picturedTrack = [](const QImage &image) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            QByteArray payload = QByteArray(1, 0) + "image/png" + QByteArray(1, 0) + QByteArray(1, 3) + QByteArray(1, 0) + png;
            QByteArray frame = "APIC";
            for (int shift = 24; shift >= 0; shift -= 8) frame.append(char((payload.size() >> shift) & 0xff));
            frame.append(QByteArray(2, 0));
            frame += payload;
            QByteArray header = "ID3";
            header.append(char(3)).append(char(0)).append(char(0));
            for (int shift = 21; shift >= 0; shift -= 7) header.append(char((frame.size() >> shift) & 0x7f));
            return header + frame;
        };
        const QString one = temp.path() + "/albums/one/1.mp3", two = temp.path() + "/albums/two/2.mp3", three = temp.path() + "/albums/three/3.mp3";
        CHECK(write(one, "no tags") && write(two, "no tags") && write(three, "no tags"));
        const auto idFor = [&](const QStringList &paths) {
            QVector<QPair<QString, QString>> members;
            for (const QString &path : paths) members.append({QString(), path});
            return CoverProvider::makeAlbumId("album-key", members, "Artist", "Merged");
        };
        CHECK(provider.requestImage(idFor({one, two, three}), &size, {}).size() == QSize(1, 1));
        // Folder artwork of the second folder is found although the first folder has none.
        QImage blue(30, 20, QImage::Format_RGB32);
        blue.fill(Qt::blue);
        CHECK(blue.save(temp.path() + "/albums/two/cover.png"));
        CoverProvider::retryMissingCovers();
        QImage found = provider.requestImage(idFor({one, two, three}), &size, {});
        CHECK(size == blue.size() && qBlue(found.pixel(0, 0)) > 240 && qRed(found.pixel(0, 0)) < 20);
        // Every folder of the album shares one cached cover: the same album key with another member list finds it.
        CHECK(provider.requestImage(idFor({two}), nullptr, {}).size() == blue.size());
        // Folder artwork wins over a picture embedded in an earlier track.
        QImage green(16, 16, QImage::Format_RGB32);
        green.fill(Qt::green);
        const QString embeddedFirst = temp.path() + "/albums/four/4.mp3";
        CHECK(write(embeddedFirst, picturedTrack(green)));
        const auto freshId = [&](const QStringList &paths) {
            QVector<QPair<QString, QString>> members;
            for (const QString &path : paths) members.append({QString(), path});
            return CoverProvider::makeAlbumId("fresh-key", members, "Artist", "Fresh");
        };
        CHECK(provider.requestImage(freshId({embeddedFirst, two}), &size, {}).size() == blue.size());
        // With no folder artwork anywhere, a picture embedded in any track is used, also when it is not the first one.
        const QString embeddedLater = temp.path() + "/albums/five/5.mp3";
        CHECK(write(embeddedLater, picturedTrack(green)));
        const auto embeddedId = CoverProvider::makeAlbumId("embedded-key", {{QString(), one}, {QString(), embeddedLater}}, "Artist", "Embedded");
        found = provider.requestImage(embeddedId, &size, {});
        CHECK(size == green.size() && qGreen(found.pixel(0, 0)) > 240);
    }
    std::puts("tst_coverprovider: all passed");
}
