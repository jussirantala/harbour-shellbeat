#pragma once

#include "sources.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <atomic>
#include <memory>
#include <mutex>

// Opening an SSH connection to a source. Every SSH path of the app goes through openSource(), so a server with an
// alternative address (for example a VPN address next to the LAN one) is reached the same way everywhere.
//
// Host keys: the alternative address is accepted only when it presents the key pinned for the source's main address.
// With no pin on the main address it is not used at all. A key nobody has seen is never trusted automatically.
namespace SourceConnect {

enum Address { Main, Alternative };

struct Result {
    SshClient::Status status = SshClient::ConnectFailed;
    QString error;
    QString fingerprint; // the host key the server presented, when it got that far
};

// One connection try. run() blocks until it is done; abort() may be called from another thread at any time and makes
// run() return soon. Destroying a finished attempt closes its connection.
class Attempt {
public:
    virtual ~Attempt() {}
    virtual Result run() = 0;
    virtual void abort() = 0;
};

class Connector {
public:
    virtual ~Connector() {}
    // expectedFingerprint is the pinned key the server has to present before any credentials are sent.
    virtual std::unique_ptr<Attempt> create(Address which, const QString &expectedFingerprint) = 0;
};

struct Plan {
    bool hasAlternative = false;
    QString mainPin;            // pinned host key of the main address; empty when not trusted yet
    Address preferred = Main;   // tried first
    int headStartMs = 1500;     // the other address starts after this, or as soon as the first one fails
};

struct Outcome {
    std::unique_ptr<Attempt> winner; // the open connection, when status is Ok
    SshClient::Status status = SshClient::ConnectFailed;
    Address used = Main;             // the address connected through (winner)
    Address reported = Main;         // the address that error and fingerprint belong to (failure)
    QString error;
    QString fingerprint;
    bool alternativeSkipped = false; // not tried because the main address has no trusted key yet
    bool mainKeyChanged = false;
    bool mainTried = false;
    bool alternativeTried = false;
};

// Tries the addresses as described by the plan: the preferred one first, the other after the head start or as soon as
// the first fails with a connection or host key problem (never after a failed login). The first to connect wins; the
// other is aborted and closed. cancel (optional) abandons everything.
Outcome connect(const Plan &plan, Connector &connector, const std::atomic_bool *cancel = nullptr);

// The address that worked last, per source. It is remembered in memory and in the (non-secret) settings, and forgotten
// when the network changes so that the next connection tries both addresses again.
class AddressPreference : public QObject {
    Q_OBJECT
public:
    explicit AddressPreference(bool persist = true) : m_persist(persist) {}
    static AddressPreference &shared();

    Address preferred(const QString &sourceId);
    void worked(const QString &sourceId, Address address, bool mainKeyChanged = false);
    void transportFailed(const QString &sourceId); // the connection broke: the other address goes first next time
    void forget(const QString &sourceId);          // the source was edited or removed
    void networkChanged();                         // forget every preference
    bool alternativeInUse(const QString &sourceId) const; // the last connection of this session used the alternative

    QString warning(const SftpSource &source) const;

signals:
    void warningChanged();
    void selectionChanged(const QString &sourceId);

private:
    bool m_persist;
    mutable std::mutex m_mutex;
    QHash<QString, Address> m_preferred;
    QSet<QString> m_known;      // sources whose stored preference was read (or deliberately dropped)
    QSet<QString> m_inUse;
    QSet<QString> m_mainKeyWarnings;
};

// Watches the network configuration and calls AddressPreference::shared().networkChanged() when the online state or
// the default configuration changes.
class NetworkWatcher : public QObject {
    Q_OBJECT
public:
    explicit NetworkWatcher(QObject *parent = nullptr);
    ~NetworkWatcher() override;
private:
    class Impl;
    Impl *m_impl;
};

struct Info {
    bool alternativeConfigured = false;
    Address used = Main;     // on success
    Address reported = Main; // on failure: the address the status belongs to
    bool alternativeSkipped = false;
};

// Opens client for the source. mainTarget carries the credentials (and the main host/port); mainPin is the pinned
// key of the main address. Without an alternative address this is exactly SshClient::open(). On a host key problem
// client.hostKeyFingerprint() holds the key the reported address presented.
SshClient::Status openSource(SshClient &client, const SftpSource &source, const SshTarget &mainTarget, const QString &mainPin,
                             QString *error, Info *info = nullptr, const std::atomic_bool *cancel = nullptr);
// The same with the stored credentials and pin of the source.
SshClient::Status openSource(SshClient &client, const SftpSource &source, QString *error, Info *info = nullptr,
                             const std::atomic_bool *cancel = nullptr);

// Text for a host key problem reported by openSource.
QString hostKeyProblemText(SshClient::Status status, const Info &info);

}
