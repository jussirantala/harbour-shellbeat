#include "sourceconnect.h"

#include <QCoreApplication>
#include <QNetworkConfigurationManager>
#include <QNetworkConfiguration>

#include <chrono>
#include <condition_variable>
#include <thread>

namespace SourceConnect {
namespace {
Address other(Address a) { return a == Main ? Alternative : Main; }

// A failure worth trying the other address for. A refused login is final: the same credentials go to the same server.
bool tryOtherAfter(SshClient::Status status)
{
    return status == SshClient::ConnectFailed || status == SshClient::HostKeyMismatch || status == SshClient::HostKeyUnknown;
}

struct Lane {
    Address which = Main;
    std::unique_ptr<Attempt> attempt;
    std::thread thread;
    bool started = false;
    bool done = false;
    Result result;
};

QString cancelledText()
{
    return QCoreApplication::translate("SourceConnect", "Cancelled");
}

QString alternativeMismatchText()
{
    return QCoreApplication::translate("SourceConnect", "The alternative address presents a different host key than the main address. It was not used.");
}
}

Outcome connect(const Plan &plan, Connector &connector, const std::atomic_bool *cancel)
{
    Outcome out;
    const auto cancelled = [&] { return cancel && cancel->load(); };
    const bool race = plan.hasAlternative && !plan.mainPin.isEmpty();
    out.alternativeSkipped = plan.hasAlternative && !race;
    if (cancelled()) { out.error = cancelledText(); return out; }
    // Without a cancel flag, a single attempt needs no helper thread.
    if (!race && !cancel) {
        out.mainTried = true;
        std::unique_ptr<Attempt> attempt = connector.create(Main, plan.mainPin);
        const Result r = attempt->run();
        out.status = r.status;
        out.error = r.error;
        out.fingerprint = r.fingerprint;
        if (r.status == SshClient::Ok) out.winner = std::move(attempt);
        return out;
    }

    std::mutex mutex;
    std::condition_variable changed;
    Lane lanes[2];
    const Address first = race ? plan.preferred : Main;
    lanes[first].which = first;
    lanes[other(first)].which = other(first);
    const auto start = [&](Address which) {
        Lane &lane = lanes[which];
        lane.attempt = connector.create(which, plan.mainPin);
        lane.started = true;
        Attempt *attempt = lane.attempt.get();
        lane.thread = std::thread([&lane, attempt, &mutex, &changed] {
            const Result r = attempt->run();
            std::lock_guard<std::mutex> lock(mutex);
            lane.result = r;
            lane.done = true;
            changed.notify_all();
        });
    };
    start(first);
    using Clock = std::chrono::steady_clock;
    const Clock::time_point secondAt = Clock::now() + std::chrono::milliseconds(plan.headStartMs);
    int winner = -1;
    {
        std::unique_lock<std::mutex> lock(mutex);
        for (;;) {
            if (cancelled()) break;
            for (int i = 0; i < 2; ++i) {
                if (lanes[i].started && lanes[i].done && lanes[i].result.status == SshClient::Ok) { winner = i; break; }
            }
            if (winner >= 0) break;
            Lane &one = lanes[first];
            Lane &two = lanes[other(first)];
            if (race && !two.started && (Clock::now() >= secondAt || (one.done && tryOtherAfter(one.result.status)))) {
                lock.unlock();
                start(two.which);
                lock.lock();
                continue;
            }
            const bool oneFinal = one.done && !two.started; // failed in a way that does not allow the other address
            if (oneFinal || (one.done && two.started && two.done)) break;
            changed.wait_for(lock, std::chrono::milliseconds(20));
        }
    }
    // Stop whatever is still running, wait for it, and keep only the winner open.
    for (Lane &lane : lanes) {
        if (!lane.started) continue;
        bool finished;
        {
            std::lock_guard<std::mutex> lock(mutex);
            finished = lane.done;
        }
        if (!finished && &lane - lanes != winner) lane.attempt->abort();
    }
    for (Lane &lane : lanes) {
        if (lane.thread.joinable()) lane.thread.join();
    }
    out.mainTried = lanes[Main].started;
    out.alternativeTried = lanes[Alternative].started;
    if (cancelled()) { out.error = cancelledText(); return out; }
    out.mainKeyChanged = lanes[Main].started && lanes[Main].result.status == SshClient::HostKeyMismatch;
    if (winner >= 0) {
        out.status = SshClient::Ok;
        out.used = Address(winner);
        out.winner = std::move(lanes[winner].attempt);
        return out;
    }
    // No connection: report the main address, unless it simply could not be reached and the alternative got further.
    const Lane &main = lanes[Main];
    const Lane &alt = lanes[Alternative];
    out.reported = Main;
    Result shown = main.result;
    if (!main.started || (main.result.status == SshClient::ConnectFailed && alt.started && alt.result.status != SshClient::ConnectFailed)) {
        out.reported = Alternative;
        shown = alt.result;
        if (alt.result.status == SshClient::HostKeyMismatch) shown.error = alternativeMismatchText();
    }
    out.status = shown.status;
    out.error = shown.error;
    out.fingerprint = shown.fingerprint;
    return out;
}

AddressPreference &AddressPreference::shared()
{
    static AddressPreference instance(true);
    return instance;
}

namespace {
QString preferenceKey(const QString &id) { return QStringLiteral("sourceAddress/") + id; }
}

Address AddressPreference::preferred(const QString &id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_known.contains(id)) {
        m_known.insert(id);
        if (m_persist && SourceStore::isValidId(id)) {
            if (AppSettings().value(preferenceKey(id)).toString() == QLatin1String("alternative")) m_preferred.insert(id, Alternative);
        }
    }
    return m_preferred.value(id, Main);
}

void AddressPreference::worked(const QString &id, Address address, bool mainKeyChanged)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    const bool selectionDidChange = m_inUse.contains(id) != (address == Alternative);
    bool warningDidChange = false;
    if (address == Main) warningDidChange = m_mainKeyWarnings.remove(id);
    else if (mainKeyChanged && !m_mainKeyWarnings.contains(id)) {
        m_mainKeyWarnings.insert(id);
        warningDidChange = true;
    }
    const bool changed = !m_known.contains(id) || m_preferred.value(id, Main) != address;
    m_known.insert(id);
    m_preferred.insert(id, address);
    if (address == Alternative) m_inUse.insert(id);
    else m_inUse.remove(id);
    if (m_persist && changed && SourceStore::isValidId(id)) {
        AppSettings settings;
        settings.setValue(preferenceKey(id), address == Alternative ? QStringLiteral("alternative") : QStringLiteral("main"));
        settings.sync();
    }
    lock.unlock();
    if (selectionDidChange) emit selectionChanged(id);
    if (warningDidChange) emit warningChanged();
}

void AddressPreference::transportFailed(const QString &id)
{
    const Address current = preferred(id);
    std::lock_guard<std::mutex> lock(m_mutex);
    m_preferred.insert(id, other(current)); // in memory only; the next success stores the real answer
}

void AddressPreference::forget(const QString &id)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_preferred.remove(id);
    m_known.insert(id); // do not read the old stored value again
    const bool wasAlternative = m_inUse.remove(id);
    const bool hadWarning = m_mainKeyWarnings.remove(id);
    if (m_persist && SourceStore::isValidId(id)) {
        AppSettings settings;
        settings.remove(preferenceKey(id));
        settings.sync();
    }
    lock.unlock();
    if (wasAlternative) emit selectionChanged(id);
    if (hadWarning) emit warningChanged();
}

void AddressPreference::networkChanged()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_preferred.clear();
    if (m_persist) {
        AppSettings settings;
        settings.remove(QStringLiteral("sourceAddress"));
        settings.sync();
    }
}

bool AddressPreference::alternativeInUse(const QString &id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_inUse.contains(id);
}

QString AddressPreference::warning(const SftpSource &source) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_mainKeyWarnings.contains(source.id)) return QString();
    return QCoreApplication::translate("SourceConnect", "WARNING: the main address (%1) presented a changed host key. Connected through the trusted alternative address.")
        .arg(SourceStore::formatAddress(source.host, source.port));
}

class NetworkWatcher::Impl {
public:
    QNetworkConfigurationManager manager;
    QString defaultId;
};

NetworkWatcher::NetworkWatcher(QObject *parent) : QObject(parent), m_impl(new Impl)
{
    m_impl->defaultId = m_impl->manager.defaultConfiguration().identifier();
    connect(&m_impl->manager, &QNetworkConfigurationManager::onlineStateChanged, this, [](bool) {
        AddressPreference::shared().networkChanged();
    });
    const auto checkDefault = [this] {
        const QString now = m_impl->manager.defaultConfiguration().identifier();
        if (now == m_impl->defaultId) return;
        m_impl->defaultId = now;
        AddressPreference::shared().networkChanged();
    };
    connect(&m_impl->manager, &QNetworkConfigurationManager::configurationChanged, this, checkDefault);
    connect(&m_impl->manager, &QNetworkConfigurationManager::configurationAdded, this, checkDefault);
    connect(&m_impl->manager, &QNetworkConfigurationManager::configurationRemoved, this, checkDefault);
}

NetworkWatcher::~NetworkWatcher() { delete m_impl; }

namespace {
class SshAttempt : public Attempt {
public:
    SshAttempt(const SshTarget &target, const QString &expected) : m_target(target), m_expected(expected) {}
    Result run() override
    {
        Result r;
        r.status = m_client.open(m_target, m_expected, &r.error);
        r.fingerprint = m_client.hostKeyFingerprint();
        return r;
    }
    void abort() override { m_client.abort(); }
    SshClient &client() { return m_client; }
private:
    SshTarget m_target;
    QString m_expected;
    SshClient m_client;
};

class SshConnector : public Connector {
public:
    SshConnector(const SftpSource &source, const SshTarget &main) : m_source(source), m_main(main) {}
    std::unique_ptr<Attempt> create(Address which, const QString &expected) override
    {
        SshTarget target = m_main;
        if (which == Alternative) {
            target.host = m_source.altHost;
            target.port = m_source.alternativePort();
        }
        return std::unique_ptr<Attempt>(new SshAttempt(target, expected));
    }
private:
    SftpSource m_source;
    SshTarget m_main;
};
}

SshClient::Status openSource(SshClient &client, const SftpSource &source, const SshTarget &mainTarget, const QString &mainPin,
                             QString *error, Info *info, const std::atomic_bool *cancel)
{
    Info local;
    Info &i = info ? *info : local;
    i = Info();
    i.alternativeConfigured = source.hasAlternative() && SourceStore::isValidId(source.id);
    if (!i.alternativeConfigured && !cancel) return client.open(mainTarget, mainPin, error);
    Plan plan;
    plan.hasAlternative = i.alternativeConfigured;
    plan.mainPin = mainPin;
    if (plan.hasAlternative && !mainPin.isEmpty()) plan.preferred = AddressPreference::shared().preferred(source.id);
    SshConnector connector(source, mainTarget);
    Outcome outcome = connect(plan, connector, cancel);
    i.alternativeSkipped = outcome.alternativeSkipped;
    if (outcome.winner) {
        client.takeFrom(static_cast<SshAttempt &>(*outcome.winner).client());
        if (plan.hasAlternative) AddressPreference::shared().worked(source.id, outcome.used, outcome.mainKeyChanged);
        i.used = outcome.used;
        return SshClient::Ok;
    }
    client.close();
    client.rememberFingerprint(outcome.fingerprint);
    *error = outcome.error;
    i.reported = outcome.reported;
    return outcome.status;
}

SshClient::Status openSource(SshClient &client, const SftpSource &source, QString *error, Info *info, const std::atomic_bool *cancel)
{
    return openSource(client, source, SourceStore::targetFor(source), SourceStore::trustedFingerprint(source.host, source.port),
                      error, info, cancel);
}

QString hostKeyProblemText(SshClient::Status status, const Info &info)
{
    if (status == SshClient::HostKeyMismatch) {
        return info.reported == Alternative
            ? alternativeMismatchText()
            : QCoreApplication::translate("SourceConnect", "WARNING: the server's host key has changed. Scanning was stopped.");
    }
    return QCoreApplication::translate("SourceConnect", "The server's host key is not trusted yet. Test the connection to review it.");
}

}
