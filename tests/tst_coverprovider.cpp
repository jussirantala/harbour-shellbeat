#include "coverprovider.h"

#include <QCoreApplication>
#include <QFile>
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
    std::puts("tst_coverprovider: all passed");
}
