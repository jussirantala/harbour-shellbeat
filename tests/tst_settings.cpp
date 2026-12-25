// Plain Qt test: settings live in <AppConfigLocation>/harbour-shellbeat.conf and survive a new AppSettings object;
// removeOrphanKeys deletes only unreferenced UUID-named key files.

#include "sources.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <thread>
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
        s.setValue("nowPlayingLyrics", true);
    }
    CHECK(QFileInfo::exists(expected));
    CHECK(AppSettings().value("qualityMode").toInt() == 1);
    CHECK(AppSettings().value("nowPlayingLyrics", false).toBool());

    SftpSource source;
    source.id = SourceStore::newId();
    source.name = "Test";
    source.host = "example.invalid";
    SourceStore::saveSources({source});
    CHECK(SourceStore::loadSources().size() == 1);

    // On/off persistence: existing configurations (no "enabled" key) stay on; the switch survives a reload.
    CHECK(SourceStore::loadSources().at(0).enabled);
    CHECK(SourceStore::isSourceEnabled(source.id));
    SourceStore::setSourceEnabled(source.id, false);
    CHECK(!SourceStore::loadSources().at(0).enabled);
    CHECK(!SourceStore::isSourceEnabled(source.id));
    CHECK(!SourceStore::isSourceEnabled(SourceStore::newId())); // unknown source
    SourceStore::setSourceEnabled(source.id, true);
    CHECK(SourceStore::isSourceEnabled(source.id));
    SourceStore::setSourceEnabled(source.id, false);
    {
        AppSettings legacy; // a configuration written before the switch existed has no "enabled" key
        legacy.remove("sftpSources/1/enabled");
        legacy.sync();
    }
    CHECK(SourceStore::loadSources().at(0).enabled);
    CHECK(SourceStore::disabledFolders().isEmpty());
    SourceStore::setFolderEnabled("/music/a", false);
    SourceStore::setFolderEnabled("/music/b", false);
    SourceStore::setFolderEnabled("/music/a", false); // no duplicate entry
    CHECK((SourceStore::disabledFolders() == QStringList{"/music/b", "/music/a"}));
    SourceStore::setFolderEnabled("/music/b", true);
    CHECK((SourceStore::disabledFolders() == QStringList{"/music/a"}));
    CHECK(SourceStore::loadSources().size() == 1); // saving another source keeps the folder switches
    SourceStore::saveSources(SourceStore::loadSources());
    CHECK((SourceStore::disabledFolders() == QStringList{"/music/a"}));

    // Pinned host keys: trust, replace, forget.
    CHECK(SourceStore::trustedFingerprint("Host.example", 22).isEmpty());
    SourceStore::trustFingerprint("Host.example", 22, "SHA256:old");
    CHECK(SourceStore::trustedFingerprint("Host.example", 22) == "SHA256:old");
    SourceStore::trustFingerprint("Host.example", 22, "SHA256:new");
    CHECK(SourceStore::trustedFingerprint("Host.example", 22) == "SHA256:new");
    SourceStore::trustFingerprint("Host.example", 2222, "SHA256:other");
    SourceStore::forgetFingerprint("Host.example", 22);
    CHECK(SourceStore::trustedFingerprint("Host.example", 22).isEmpty());
    CHECK(SourceStore::trustedFingerprint("Host.example", 2222) == "SHA256:other");

    const QString kept = SourceStore::keyFilePath(source.id);
    const QString orphan = SourceStore::keyFilePath(SourceStore::newId());
    const QString foreign = QFileInfo(kept).dir().filePath("not-a-uuid");
    touch(kept);
    touch(orphan);
    touch(foreign);
    SourceStore::removeOrphanKeys();
    CHECK(QFile::exists(kept));
    CHECK(!QFile::exists(orphan));
    CHECK(QFile::exists(foreign));

    CHECK(SourceStore::isValidId("0123abcd-0123-abcd-0123-0123456789ab"));
    CHECK(!SourceStore::isValidId(""));
    CHECK(!SourceStore::isValidId("0123ABCD-0123-abcd-0123-0123456789ab"));
    CHECK(!SourceStore::isValidId("0123abcd-0123-abcd-0123-0123456789abc"));
    CHECK(!SourceStore::isValidId("0123abcd_0123-abcd-0123-0123456789ab"));
    CHECK(!SourceStore::isValidId("../../0123-abcd-0123-0123456789ab"));

    // What a saved edit makes a source scan again: the address, user, folder and scan mode; not the name or the login.
    {
        SftpSource before;
        before.id = SourceStore::newId();
        before.name = "Home";
        before.host = "Server.example";
        before.port = 22;
        before.user = "me";
        before.root = "/music";
        const auto needsRescan = [&](const SftpSource &after) { return SourceStore::sourceChangeNeedsRescan(before, after); };
        CHECK(!needsRescan(before));
        SftpSource after = before;
        after.name = "Renamed";
        CHECK(!needsRescan(after)); // name
        after = before;
        after.useKey = true;
        CHECK(!needsRescan(after)); // password <-> key login
        after = before;
        after.enabled = false;
        CHECK(!needsRescan(after)); // editing never switches a source on or off
        after = before;
        after.host = "SERVER.example";
        CHECK(!needsRescan(after)); // host names do not depend on case
        after.host = "other.example";
        CHECK(needsRescan(after));
        after = before; after.port = 2222;
        CHECK(needsRescan(after));
        after = before; after.user = "you";
        CHECK(needsRescan(after));
        after = before; after.root = "/music/rock";
        CHECK(needsRescan(after));
        after = before; after.scanMode = 1;
        CHECK(needsRescan(after));
        // The alternative address: added, removed, changed; "the main port" is the same as that port spelled out.
        after = before; after.altHost = "vpn.example";
        CHECK(needsRescan(after));
        SftpSource withAlternative = after;
        before = withAlternative;
        CHECK(!needsRescan(withAlternative));
        after = withAlternative; after.altPort = 22;
        CHECK(!needsRescan(after));
        after = withAlternative; after.altPort = 2200;
        CHECK(needsRescan(after));
        after = withAlternative; after.altHost = "other-vpn.example";
        CHECK(needsRescan(after));
        after = withAlternative; after.altHost.clear();
        CHECK(needsRescan(after));
        after = withAlternative; after.altPort = 22; after.name = "Renamed";
        CHECK(!needsRescan(after));
    }

    // Scan, stream, download, lyrics and cover threads validate ids at the same time.
    std::atomic<int> wrong(0);
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&wrong]() {
            for (int i = 0; i < 20000; ++i) {
                if (!SourceStore::isValidId("0123abcd-0123-abcd-0123-0123456789ab")) ++wrong;
                if (SourceStore::isValidId("0123abcd-0123-abcd-0123-0123456789a!")) ++wrong;
            }
        });
    }
    for (std::thread &thread : threads) thread.join();
    CHECK(wrong == 0);

    if (failures == 0) std::puts("tst_settings: all passed");
    return failures ? 1 : 0;
}
