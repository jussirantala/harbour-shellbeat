// Address choice and race logic of SourceConnect with a fake connector: no network, no server.

#include "sourceconnect.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

using namespace SourceConnect;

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

// What a fake address does: takes delayMs (or until aborted when hang is set), then either does not answer
// (ConnectFailed) or presents `key`, which has to equal the expected key to get in.
struct Behaviour {
    bool reachable = true;
    int delayMs = 0;
    bool hang = false;
    QString key;
    bool authFails = false;
};

struct Record {
    std::mutex mutex;
    QList<Address> created;
    QHash<int, QString> expected; // address -> expected key it was given
    std::atomic<int> aborted{0};
    std::atomic<int> destroyed{0};
    std::atomic<int> destroyedAborted{0};
};

class FakeAttempt : public Attempt {
public:
    FakeAttempt(Address which, Behaviour b, QString expected, Record *record)
        : m_which(which), m_b(b), m_expected(expected), m_record(record) {}
    ~FakeAttempt() override
    {
        ++m_record->destroyed;
        if (m_aborted) ++m_record->destroyedAborted;
    }
    Result run() override
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_b.hang) m_cv.wait(lock, [&] { return m_aborted.load(); });
        else if (m_b.delayMs > 0) m_cv.wait_for(lock, std::chrono::milliseconds(m_b.delayMs), [&] { return m_aborted.load(); });
        Result r;
        if (m_aborted) { r.error = QStringLiteral("Cancelled"); return r; }
        if (!m_b.reachable) { r.error = QStringLiteral("Cannot connect to server"); return r; }
        r.fingerprint = m_b.key;
        if (m_expected.isEmpty()) { r.status = SshClient::HostKeyUnknown; return r; }
        if (m_b.key != m_expected) { r.status = SshClient::HostKeyMismatch; r.error = QStringLiteral("The host key has changed"); return r; }
        if (m_b.authFails) { r.status = SshClient::AuthFailed; r.error = QStringLiteral("Password authentication failed"); return r; }
        r.status = SshClient::Ok;
        return r;
    }
    void abort() override
    {
        ++m_record->aborted;
        m_aborted = true;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cv.notify_all();
    }
private:
    Address m_which;
    Behaviour m_b;
    QString m_expected;
    Record *m_record;
    std::atomic_bool m_aborted{false};
    std::mutex m_mutex;
    std::condition_variable m_cv;
};

class FakeConnector : public Connector {
public:
    Behaviour main, alt;
    Record record;
    std::unique_ptr<Attempt> create(Address which, const QString &expected) override
    {
        std::lock_guard<std::mutex> lock(record.mutex);
        record.created.append(which);
        record.expected.insert(int(which), expected);
        return std::unique_ptr<Attempt>(new FakeAttempt(which, which == Main ? main : alt, expected, &record));
    }
};

const QString keyA = QStringLiteral("SHA256:AAAA");
const QString keyB = QStringLiteral("SHA256:BBBB");

Plan planWith(bool alternative, const QString &pin, Address preferred = Main, int headStart = 60)
{
    Plan plan;
    plan.hasAlternative = alternative;
    plan.mainPin = pin;
    plan.preferred = preferred;
    plan.headStartMs = headStart;
    return plan;
}

void mainWorks()
{
    FakeConnector c;
    c.main.key = keyA; c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA), c);
    CHECK(o.status == SshClient::Ok && o.used == Main && o.winner);
    CHECK(c.record.created == QList<Address>{Main}); // the alternative never started
}

void mainDownAlternativeTakesOver()
{
    FakeConnector c;
    c.main.reachable = false;
    c.alt.key = keyA;
    Plan plan = planWith(true, keyA, Main, 5000);
    const auto start = std::chrono::steady_clock::now();
    Outcome o = connect(plan, c);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    CHECK(o.status == SshClient::Ok && o.used == Alternative && o.winner);
    CHECK(took < 2000); // started when the main address failed, not after the head start
    CHECK(c.record.expected.value(int(Alternative)) == keyA); // it had to present the main address's key
}

void slowMainLosesToAlternativeAndIsClosed()
{
    FakeConnector c;
    c.main.hang = true; // never answers
    c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA, Main, 50), c);
    CHECK(o.status == SshClient::Ok && o.used == Alternative);
    CHECK(c.record.aborted == 1 && c.record.destroyedAborted == 1); // the loser was told to stop and is closed
    o.winner.reset();
    CHECK(c.record.destroyed == 2);
}

void fastMainBeatsRunningAlternative()
{
    FakeConnector c;
    c.main.delayMs = 120; c.main.key = keyA;
    c.alt.hang = true;
    Outcome o = connect(planWith(true, keyA, Main, 30), c); // the alternative started during main's wait
    CHECK(o.status == SshClient::Ok && o.used == Main);
    CHECK(c.record.created.size() == 2 && c.record.aborted == 1 && c.record.destroyedAborted == 1);
}

void rememberedAlternativeGoesFirst()
{
    AddressPreference preference(false);
    CHECK(preference.preferred("id") == Main);
    preference.worked("id", Alternative);
    CHECK(preference.preferred("id") == Alternative && preference.alternativeInUse("id"));
    FakeConnector c;
    c.main.key = keyA; c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA, preference.preferred("id"), 5000), c);
    CHECK(o.used == Alternative && c.record.created == QList<Address>{Alternative});
    // A broken connection: the other address goes first.
    preference.transportFailed("id");
    CHECK(preference.preferred("id") == Main);
    preference.transportFailed("id");
    CHECK(preference.preferred("id") == Alternative);
    // A fresh success for the main address ends the "in use" mark.
    preference.worked("id", Main);
    CHECK(!preference.alternativeInUse("id"));
}

void networkChangeForgets()
{
    AddressPreference preference(false);
    preference.worked("one", Alternative);
    preference.worked("two", Alternative);
    preference.networkChanged();
    CHECK(preference.preferred("one") == Main && preference.preferred("two") == Main);
    // With nothing remembered the main address is tried first and the other one starts after the head start.
    FakeConnector c;
    c.main.delayMs = 150; c.main.key = keyA; c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA, preference.preferred("one"), 20), c);
    CHECK(c.record.created == (QList<Address>{Main, Alternative}));
    CHECK(o.status == SshClient::Ok && o.used == Alternative); // answered first
}

void alternativeWithOtherKeyIsRejected()
{
    FakeConnector c;
    c.main.reachable = false;
    c.alt.key = keyB; // another machine, or someone in the middle
    Plan plan = planWith(true, keyA, Main, 5000);
    Outcome o = connect(plan, c);
    CHECK(o.status == SshClient::HostKeyMismatch && !o.winner);
    CHECK(o.reported == Alternative && o.fingerprint == keyB); // the UI shows what the alternative presented
    CHECK(o.error.contains("alternative address"));
}

void changedMainKeyWarnsWhenAlternativeWorks()
{
    FakeConnector c;
    c.main.key = keyB;
    c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA, Main, 5000), c);
    CHECK(o.status == SshClient::Ok && o.used == Alternative && o.mainKeyChanged);
    CHECK(c.record.expected.value(int(Alternative)) == keyA);

    AddressPreference preference(false);
    SftpSource source;
    source.id = "id";
    source.host = "main.example.com";
    int selections = 0, warnings = 0;
    QObject::connect(&preference, &AddressPreference::selectionChanged, [&](const QString &id) {
        CHECK(id == source.id);
        ++selections;
    });
    QObject::connect(&preference, &AddressPreference::warningChanged, [&] { ++warnings; });
    preference.worked(source.id, o.used, o.mainKeyChanged);
    CHECK(preference.alternativeInUse(source.id) && selections == 1 && warnings == 1);
    CHECK(preference.warning(source).contains(source.host));
    preference.worked(source.id, Alternative); // the main host was not rechecked
    CHECK(selections == 1 && warnings == 1 && !preference.warning(source).isEmpty());
    preference.worked(source.id, Main);
    CHECK(selections == 2 && warnings == 2 && preference.warning(source).isEmpty());
}

void noPinOnMainMeansNoAlternative()
{
    FakeConnector c;
    c.main.reachable = false;
    c.alt.key = keyA;
    Outcome o = connect(planWith(true, QString(), Main, 10), c);
    CHECK(!o.winner && o.alternativeSkipped && c.record.created == QList<Address>{Main});
    // The main address answers with a key nobody has seen: the usual trust prompt for the main address.
    FakeConnector d;
    d.main.key = keyA;
    d.alt.key = keyA;
    Outcome p = connect(planWith(true, QString(), Main, 10), d);
    CHECK(p.status == SshClient::HostKeyUnknown && p.fingerprint == keyA && p.reported == Main && d.record.created == QList<Address>{Main});
}

void noAlternativeIsTheOldBehaviour()
{
    FakeConnector c;
    c.main.key = keyA; c.alt.key = keyA;
    Outcome o = connect(planWith(false, keyA, Alternative), c); // the preference is irrelevant
    CHECK(o.status == SshClient::Ok && o.used == Main && c.record.created == QList<Address>{Main});
    FakeConnector d;
    d.main.reachable = false;
    Outcome p = connect(planWith(false, keyA), d);
    CHECK(p.status == SshClient::ConnectFailed && !p.alternativeSkipped && d.record.created == QList<Address>{Main});
    FakeConnector e;
    e.main.key = keyB;
    Outcome q = connect(planWith(false, keyA), e);
    CHECK(q.status == SshClient::HostKeyMismatch && q.reported == Main && q.fingerprint == keyB);
}

void failedLoginDoesNotTryTheOtherAddress()
{
    FakeConnector c;
    c.main.key = keyA; c.main.authFails = true;
    c.alt.key = keyA;
    Outcome o = connect(planWith(true, keyA, Main, 300), c);
    CHECK(o.status == SshClient::AuthFailed && c.record.created == QList<Address>{Main});
}

void bothDownReportsTheMainAddress()
{
    FakeConnector c;
    c.main.reachable = false; c.alt.reachable = false;
    Outcome o = connect(planWith(true, keyA, Main, 10), c);
    CHECK(o.status == SshClient::ConnectFailed && o.reported == Main && o.error == "Cannot connect to server");
    CHECK(c.record.created.size() == 2);
}

void cancelAbandonsEverything()
{
    FakeConnector c;
    c.main.hang = true; c.alt.hang = true;
    std::atomic_bool cancel{false};
    std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)); cancel = true; });
    Outcome o = connect(planWith(true, keyA, Main, 20), c, &cancel);
    later.join();
    CHECK(!o.winner && o.status != SshClient::Ok);
    CHECK(c.record.aborted == 2 && c.record.destroyed == 2);
}

void cancelAbandonsSingleAddress()
{
    for (const bool hasAlternative : {false, true}) { // no alternative, or alternative disabled by missing main pin
        FakeConnector c;
        c.main.hang = true;
        std::atomic_bool cancel{false};
        std::thread later([&] {
            for (;;) {
                {
                    std::lock_guard<std::mutex> lock(c.record.mutex);
                    if (!c.record.created.isEmpty()) break;
                }
                std::this_thread::yield();
            }
            cancel = true;
        });
        const Outcome o = connect(planWith(hasAlternative, QString()), c, &cancel);
        later.join();
        CHECK(!o.winner && o.status == SshClient::ConnectFailed && o.error == "Cancelled");
        CHECK(c.record.created == QList<Address>{Main} && c.record.aborted == 1 && c.record.destroyed == 1);
        FakeConnector notStarted;
        CHECK(!connect(planWith(hasAlternative, QString()), notStarted, &cancel).winner);
        CHECK(notStarted.record.created.isEmpty());
    }
}

void persistedPreference()
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + "/config").toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + "/data").toUtf8());
    const QString id = SourceStore::newId();
    {
        AddressPreference first(true);
        CHECK(first.preferred(id) == Main);
        first.worked(id, Alternative);
    }
    AddressPreference second(true); // "the next launch"
    CHECK(second.preferred(id) == Alternative && !second.alternativeInUse(id)); // not in use until it connects
    second.networkChanged();
    AddressPreference third(true);
    CHECK(third.preferred(id) == Main);
    second.worked(id, Alternative);
    second.forget(id);
    AddressPreference fourth(true);
    CHECK(fourth.preferred(id) == Main);
}

void addressParsing()
{
    QString host;
    int port = -1;
    CHECK(SourceStore::parseAddress("nas.example", &host, &port) && host == "nas.example" && port == 0);
    CHECK(SourceStore::parseAddress(" 198.51.100.2:2222 ", &host, &port) && host == "198.51.100.2" && port == 2222);
    CHECK(SourceStore::parseAddress("[fd00::2]:2200", &host, &port) && host == "fd00::2" && port == 2200);
    CHECK(SourceStore::parseAddress("[fd00::2]", &host, &port) && host == "fd00::2" && port == 0);
    CHECK(SourceStore::parseAddress("fd00::2", &host, &port) && host == "fd00::2" && port == 0);
    CHECK(!SourceStore::parseAddress("", &host, &port));
    CHECK(!SourceStore::parseAddress("host:", &host, &port));
    CHECK(!SourceStore::parseAddress("host:0", &host, &port) && !SourceStore::parseAddress("host:70000", &host, &port));
    CHECK(!SourceStore::parseAddress("host:abc", &host, &port) && !SourceStore::parseAddress("a b", &host, &port));
    CHECK(!SourceStore::parseAddress("a/b", &host, &port) && !SourceStore::parseAddress("[]", &host, &port));
    CHECK(SourceStore::formatAddress("198.51.100.2", 2222) == "198.51.100.2:2222" && SourceStore::formatAddress("fd00::2", 0) == "fd00::2");
    CHECK(SourceStore::formatAddress("fd00::2", 22) == "[fd00::2]:22");
}

void sourceFieldsPersist()
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + "/config").toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + "/data").toUtf8());
    SftpSource s;
    s.id = SourceStore::newId();
    s.host = "lan.example";
    s.altHost = "vpn.example";
    s.altPort = 2200;
    SftpSource plain;
    plain.id = SourceStore::newId();
    plain.host = "other.example";
    SourceStore::saveSources({s, plain});
    const QVector<SftpSource> loaded = SourceStore::loadSources();
    CHECK(loaded.size() == 2 && loaded[0].hasAlternative() && loaded[0].altHost == "vpn.example" && loaded[0].alternativePort() == 2200);
    CHECK(!loaded[1].hasAlternative() && loaded[1].alternativePort() == loaded[1].port);
    SftpSource noPort = s;
    noPort.altPort = 0;
    CHECK(noPort.alternativePort() == noPort.port); // no port given: the main port
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    mainWorks();
    mainDownAlternativeTakesOver();
    slowMainLosesToAlternativeAndIsClosed();
    fastMainBeatsRunningAlternative();
    rememberedAlternativeGoesFirst();
    networkChangeForgets();
    alternativeWithOtherKeyIsRejected();
    changedMainKeyWarnsWhenAlternativeWorks();
    noPinOnMainMeansNoAlternative();
    noAlternativeIsTheOldBehaviour();
    failedLoginDoesNotTryTheOtherAddress();
    bothDownReportsTheMainAddress();
    cancelAbandonsEverything();
    cancelAbandonsSingleAddress();
    persistedPreference();
    addressParsing();
    sourceFieldsPersist();
    std::puts(failures ? "FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
