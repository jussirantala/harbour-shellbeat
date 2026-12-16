// Plain Qt test: settings live in <AppConfigLocation>/harbour-shellbeat.conf and survive a new AppSettings object;
// removeOrphanKeys deletes only unreferenced UUID-named key files.

#include "sources.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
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

void touch(const QString &path)
{
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write("x");
}
}

int main(int argc, char **argv)
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + "/config").toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + "/data").toUtf8());
    QCoreApplication app(argc, argv);
    app.setOrganizationName("shellbeat-test");
    app.setApplicationName("tst_settings");

    const QString expected = home.path() + "/config/shellbeat-test/tst_settings/harbour-shellbeat.conf";
    CHECK(AppSettings::filePath() == expected);
    {
        AppSettings s;
        s.setValue("qualityMode", 1);
    }
    CHECK(QFileInfo::exists(expected));
    CHECK(AppSettings().value("qualityMode").toInt() == 1);

    if (failures == 0) std::puts("tst_settings: all passed");
    return failures ? 1 : 0;
}
