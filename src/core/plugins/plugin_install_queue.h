#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <optional>

namespace arachnel::core {

struct PluginInstallRequest {
    QString path;
    QString pluginId; // empty when the package was picked by the user
    bool ownsFile = false; // downloaded temp package, removed by the queue
    bool autoUpdate = false;
    bool userInitiated = false;
    bool noticed = false;
};

enum class PluginInstallOutcome { Installed, Failed, Busy };

struct PluginRemovalActivity {
    bool shutdown = false;
    bool installing = false;
    bool catalog = false;
    bool drainingCatalog = false;
    bool addons = false;
    bool workers = false;

    bool workInFlight() const { return installing || catalog || drainingCatalog || addons || workers; }
};

// Only an individual uninstall has a host-side post-hook check. Shutdown and
// destruction must always run the full lifetime barrier.
inline bool pluginUnloadMayDefer(bool uninstallWithPostCheck, bool shuttingDown, bool workInFlight)
{
    return uninstallWithPostCheck && !shuttingDown && workInFlight;
}

enum class PluginRemovalDecision { Wait, Remove, TimedOut, Cancel };

inline PluginRemovalDecision pluginRemovalDecision(const PluginRemovalActivity& activity,
                                                   qint64 elapsedMs)
{
    if (activity.shutdown)
        return PluginRemovalDecision::Cancel;
    if (!activity.workInFlight())
        return PluginRemovalDecision::Remove;
    return elapsedMs >= 30000 ? PluginRemovalDecision::TimedOut : PluginRemovalDecision::Wait;
}

/** Holds plugin packages back while plugin code is running. GUI thread only. */
class PluginInstallQueue : public QObject
{
public:
    struct Hooks {
        std::function<bool()> isBusy;
        std::function<bool()> isDownloading;
        std::function<PluginInstallOutcome(const PluginInstallRequest&)> install;
        /** A user's install has to wait for downloads. */
        std::function<void()> postponed;
        /** Nothing left to install. */
        std::function<void()> drained;
    };

    explicit PluginInstallQueue(Hooks hooks, QObject* parent = nullptr, int pollMs = 500);

    /** Installs right away when idle. A newer package for the same plugin or path wins. */
    void enqueue(PluginInstallRequest request);
    void discard(const QString& pluginId);
    void drain();
    /** Drop everything and ignore later requests. */
    void stop();

    bool isEmpty() const { return m_items.isEmpty() && !m_current; }
    bool hasAutoUpdate() const;

private:
    static QString keyOf(const PluginInstallRequest& request);
    static void removeOwnedFile(const PluginInstallRequest& request);
    void noticePostponed();

    Hooks m_hooks;
    QTimer m_timer;
    QList<PluginInstallRequest> m_items;
    std::optional<PluginInstallRequest> m_current;
    int m_serial = 0;
    bool m_stopped = false;
};

} // namespace arachnel::core
