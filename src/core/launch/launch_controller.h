#pragma once

#include "library_model.h"
#include "wine_error_probe.h"
#include "shell_discovery_state.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QSharedPointer>
#include <functional>

namespace arachnel::core {

class PluginHost;
class ProtonManager;
class SettingsStore;
class SteamlessService;
class ShellGameLaunch;

class LaunchController : public QObject
{
    Q_OBJECT

public:
    struct Hooks {
        std::function<void(const QString&)> notice;
        std::function<bool(const LibraryGame&)> ensureRuntime;
        std::function<void(const QString&)> touchLastPlayed;
        std::function<void(const QString& gameId, bool enabled)> setOnlineFixEnabled;
        std::function<void(const QString& gameId, const QString& optionId)> setSelectedLaunchOption;
    };

    LaunchController(LibraryModel* library, SettingsStore* settings, PluginHost* plugins,
                     ProtonManager* protons, SteamlessService* steamless, Hooks hooks,
                     QObject* parent = nullptr);
    bool gameRunning() const { return !m_gameId.isEmpty(); }
    bool gameUntracked() const { return gameRunning()
        && m_shellDiscovery.phase() == ShellDiscoveryState::Phase::Untracked; }
    bool canRetryGameTracking() const;
    QString untrackedToken() const;
    QString runningGameId() const { return m_gameId; }
    QString runningGameTitle() const { return m_gameTitle; }
    QString runningGameCoverUrl() const { return m_gameCoverUrl; }

    QString launchLogText() const;
    QString launchLogText(const QString& gameId) const;
    QString launchLogHeadline(const QString& gameId) const;
    QString launchLogFilePath() const;
    QString launchLogFilePath(const QString& gameId) const;
    bool hasLaunchLog(const QString& gameId) const;

    QVector<GameLaunchOption> availableLaunchOptions(const QString& gameId) const;
    void launchGame(const QString& gameId, const QString& optionId = {});
    void setGameSelectedLaunchOption(const QString& gameId, const QString& optionId);
    void stopRunningGame();
    void retryGameTracking();
    void dismissUntrackedGame(const QString& token);

signals:
    void runningGameChanged();
    /** Emitted when a tracked session ends. elapsedMs is wall time since markRunning.
     *  suppressQuickExitLog: OF auto-retry or the user closed the game - don't pop the log. */
    void launchSessionEnded(const QString& gameId, qint64 elapsedMs, bool suppressQuickExitLog);
    void launchOptionSelectionRequested(const QString& gameId,
                                        const QVector<arachnel::core::GameLaunchOption>& options);

private:
    void markRunning(const LibraryGame& game, qint64 processId, bool watchingOnlineFix,
                     const WineErrorWatchHints& watchHints,
                     QSharedPointer<ShellGameLaunch> shellGame, const QElapsedTimer& launchClock);
    void clearRunning(bool allowOnlineFixFallback, bool suppressQuickExitLog = false,
                     int exitCode = -1);
    void pollRunningGame();
    void notifyUntracked(const QString& reason = QStringLiteral("discovery"));
    void stopShellGame();
    void handleOnlineFixLaunchFailure(const QString& gameId, const QString& reason);
    void terminateTrackedLaunch();
    void logLine(const QString& line);
    LibraryModel* m_library;
    SettingsStore* m_settings;
    PluginHost* m_plugins;
    ProtonManager* m_protons = nullptr;
    SteamlessService* m_steamless = nullptr;
    Hooks m_hooks;
    QString m_gameId;
    QString m_gameTitle;
    QString m_gameCoverUrl;
    qint64 m_processId = 0;
    QTimer* m_timer = nullptr;
    QString m_logGameId;
    QStringList m_launchLogLines;
    QDateTime m_launchStartedAt;
    QString m_lastSessionGameId;
    qint64 m_lastSessionElapsedMs = -1;
    bool m_watchingOnlineFix = false;
    bool m_onlineFixFallbackUsed = false;
    bool m_relaunchWithoutOnlineFix = false;
    bool m_sawGameExecutable = false;
    bool m_userStopped = false;
    QDateTime m_onlineFixWatchUntil;
    WineErrorWatchHints m_watchHints;
    QSharedPointer<ShellGameLaunch> m_shellGame;
    bool m_shellGameAdopted = false;
    ShellDiscoveryState m_shellDiscovery;
    QElapsedTimer m_shellClock;
    quint64 m_launchGeneration = 0;
};

} // namespace arachnel::core
