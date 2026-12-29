#pragma once

#include "launch_resolver.h"

#include <QString>
#include <QSharedPointer>

namespace arachnel::core {

class ShellGameLaunch;

class ProcessLauncher
{
public:
    /**
     * Launch detached. When logFilePath is set, the child's stdout/stderr are
     * redirected there so Proton/Wine diagnostics are captured for the UI log.
     */
    static bool launch(const ResolvedLaunch& launch, QString* errorOut = nullptr,
                       qint64* processIdOut = nullptr, const QString& logFilePath = {},
                       bool observeShellGame = false,
                       QSharedPointer<ShellGameLaunch>* shellGameOut = nullptr);
};

class ShellGameLaunch
{
public:
    ShellGameLaunch(quintptr shellHandle, qint64 shellPid, quint64 shellCreated, const QString& program);
    ~ShellGameLaunch();
    qint64 tryAdoptGame();
    QString diagnosticSummary() const;
    QString shellStatusSummary() const;
    bool shellIsRunning() const;
    bool lastProbeWasNoMatch() const { return m_lastProbeWasNoMatch; }
    bool canProbeAgain() const {
        return !m_ambiguous && m_shellHandle && m_shellPid > 0 && m_shellCreated;
    }

private:
    quintptr m_shellHandle;
    qint64 m_shellPid;
    quint64 m_shellCreated;
    QString m_program;
    bool m_ambiguous = false;
    bool m_lastProbeWasNoMatch = false;
    int m_probeCount = 0;
    int m_lastChildren = 0;
    int m_lastUnreadable = 0;
    int m_lastPathMatches = 0;
    int m_lastEligible = 0;
    int m_seenChildren = 0;
    int m_seenPathMatches = 0;
    int m_seenEligible = 0;
    quint32 m_lastError = 0;
    QString m_lastReason = QStringLiteral("not_probed");
};

} // namespace arachnel::core
