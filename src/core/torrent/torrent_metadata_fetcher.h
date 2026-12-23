#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <mutex>

namespace arachnel::core {

QString magnetInfoHashKey(const QString& magnetUri);

struct ProbeResult {
    QStringList fileNames;
    // False when a failure says nothing about the magnet: cancelled, offline or a local error.
    bool conclusive = false;
};

// One libtorrent session for the whole run: every teardown leaks threads. Calls block, keep off the GUI.
class MagnetProbeSession
{
public:
    MagnetProbeSession();
    ~MagnetProbeSession();

    ProbeResult probe(const QString& magnetUri, int timeoutMs = 12000);

    // Stops the DHT until the next probe; does nothing while one is running.
    void park();

    // Destroys the session. No probe may be running.
    void close();

    // Safe from any thread and never blocks: running and later probes give up.
    void cancel() { m_cancelled = true; }

private:
    struct Session;

    qint64 dhtBytesIn();

    std::mutex m_mutex; // guards the two below and alert popping, never taken by the GUI thread
    std::unique_ptr<Session> m_session;
    int m_running = 0;
    std::atomic<bool> m_cancelled{false};
};

} // namespace arachnel::core
