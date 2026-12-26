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

private:
    quintptr m_shellHandle;
    qint64 m_shellPid;
    quint64 m_shellCreated;
    QString m_program;
    bool m_ambiguous = false;
};

} // namespace arachnel::core
