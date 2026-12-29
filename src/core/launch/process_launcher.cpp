#include "process_launcher.h"

#include "crash_log.h"
#include "process_tracker.h"
#include "shell_game_match.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSet>

#include <algorithm>
#include <string>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#elif defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace arachnel::core {
namespace {

#if defined(Q_OS_WIN)

QString quoteWindowsArg(const QString& text)
{
    if (text.isEmpty())
        return QStringLiteral("\"\"");
    if (!text.contains(QLatin1Char(' ')) && !text.contains(QLatin1Char('\t'))
        && !text.contains(QLatin1Char('"')))
        return text;

    QString escaped;
    escaped.reserve(text.size() + 4);
    escaped += QLatin1Char('"');
    int backslashes = 0;
    for (const QChar ch : text) {
        if (ch == QLatin1Char('\\')) {
            ++backslashes;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            escaped += QString(backslashes * 2 + 1, QLatin1Char('\\'));
            backslashes = 0;
            escaped += QLatin1Char('"');
            continue;
        }
        if (backslashes > 0) {
            escaped += QString(backslashes, QLatin1Char('\\'));
            backslashes = 0;
        }
        escaped += ch;
    }
    if (backslashes > 0)
        escaped += QString(backslashes * 2, QLatin1Char('\\'));
    escaped += QLatin1Char('"');
    return escaped;
}

void setLaunchFailed(QString* errorOut, DWORD winError)
{
    if (!errorOut)
        return;
    *errorOut = QCoreApplication::translate("Core", "Failed to start process")
                + QStringLiteral(" (Win32 %1)").arg(winError);
}

bool adoptWindowsProcess(HANDLE process, qint64* processIdOut)
{
    if (!process || process == INVALID_HANDLE_VALUE)
        return false;
    const DWORD pid = GetProcessId(process);
    if (pid == 0) {
        CloseHandle(process);
        return false;
    }
    ProcessTracker::adoptNativeHandle(static_cast<qint64>(pid),
                                      reinterpret_cast<quintptr>(process));
    if (processIdOut)
        *processIdOut = static_cast<qint64>(pid);
    return true;
}

QSet<qint64> processIdsNamed(const QString& exeName)
{
    QSet<qint64> ids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return ids;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            const QString name = QString::fromWCharArray(entry.szExeFile);
            if (name.compare(exeName, Qt::CaseInsensitive) == 0)
                ids.insert(static_cast<qint64>(entry.th32ProcessID));
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return ids;
}

bool adoptPid(qint64 pid, qint64* processIdOut)
{
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                static_cast<DWORD>(pid));
    if (!handle)
        return false;
    return adoptWindowsProcess(handle, processIdOut);
}

bool waitForNewExecutablePid(const QString& exeName, const QString& nativeProgram,
                             const QSet<qint64>& before, qint64* processIdOut)
{
    for (int i = 0; i < 15; ++i) {
        Sleep(40);
        const QSet<qint64> born = processIdsNamed(exeName) - before;
        if (born.isEmpty())
            continue;
        for (qint64 candidate : born) {
            HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                        static_cast<DWORD>(candidate));
            if (!handle)
                continue;
            wchar_t path[MAX_PATH * 4] = {};
            DWORD n = MAX_PATH * 4;
            if (QueryFullProcessImageNameW(handle, 0, path, &n)) {
                const QString image = QDir::toNativeSeparators(QString::fromWCharArray(path));
                if (image.compare(nativeProgram, Qt::CaseInsensitive) == 0) {
                    arachnel::logDiagnostic(
                        QStringLiteral("Windows detached game pid=%1").arg(candidate));
                    return adoptWindowsProcess(handle, processIdOut);
                }
            }
            CloseHandle(handle);
        }
        const qint64 pid = *born.constBegin();
        arachnel::logDiagnostic(QStringLiteral("Windows detached game pid=%1").arg(pid));
        return adoptPid(pid, processIdOut);
    }
    return false;
}

bool launchWindowsCreateProcess(const QString& nativeProgram, const QString& nativeWorkDir,
                                const QStringList& arguments, QString* errorOut,
                                qint64* processIdOut)
{
    QString command = quoteWindowsArg(nativeProgram);
    for (const QString& argument : arguments)
        command += QLatin1Char(' ') + quoteWindowsArg(argument);
    std::wstring commandW = command.toStdWString();

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNORMAL;

    PROCESS_INFORMATION info{};
    // Inherit the parent env. A rebuilt env block + CREATE_NEW_PROCESS_GROUP
    // made SteamFix / Super Meat Boy ExitProcess immediately.
    DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_BREAKAWAY_FROM_JOB;
    BOOL ok = CreateProcessW(reinterpret_cast<LPCWSTR>(nativeProgram.utf16()), commandW.data(),
                             nullptr, nullptr, FALSE, flags, nullptr,
                             nativeWorkDir.isEmpty()
                                 ? nullptr
                                 : reinterpret_cast<LPCWSTR>(nativeWorkDir.utf16()),
                             &startup, &info);
    if (!ok) {
        flags = CREATE_UNICODE_ENVIRONMENT;
        ok = CreateProcessW(reinterpret_cast<LPCWSTR>(nativeProgram.utf16()), commandW.data(),
                            nullptr, nullptr, FALSE, flags, nullptr,
                            nativeWorkDir.isEmpty()
                                ? nullptr
                                : reinterpret_cast<LPCWSTR>(nativeWorkDir.utf16()),
                            &startup, &info);
    }
    if (!ok) {
        setLaunchFailed(errorOut, GetLastError());
        return false;
    }
    CloseHandle(info.hThread);
    arachnel::logDiagnostic(
        QStringLiteral("Windows CreateProcess pid=%1").arg(info.dwProcessId));
    return adoptWindowsProcess(info.hProcess, processIdOut);
}

bool launchWindowsDetached(const ResolvedLaunch& launch, const QString& workDir, QString* errorOut,
                           qint64* processIdOut, bool observeShellGame,
                           QSharedPointer<ShellGameLaunch>* shellGameOut)
{
    const QString nativeProgram = QDir::toNativeSeparators(launch.program);
    const QString nativeWorkDir = QDir::toNativeSeparators(workDir);
    const QString exeName = QFileInfo(nativeProgram).fileName();
    const QSet<qint64> before = observeShellGame ? QSet<qint64>() : processIdsNamed(exeName);

    // Detach via `cmd /c start` so the game is not a child of the Qt process.
    // SteamFix / Super Meat Boy exit immediately when spawned from Arachnel
    // (inherited DLL directory / job). System32\cmd.exe avoids the FreeTP stub
    // planted next to the game.
    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    const QString cmdPath =
        QDir::toNativeSeparators(QString::fromWCharArray(sysDir) + QStringLiteral("\\cmd.exe"));
    QString startArgs = QStringLiteral("/c start \"\" /D %1 %2")
                            .arg(quoteWindowsArg(nativeWorkDir), quoteWindowsArg(nativeProgram));
    for (const QString& argument : launch.arguments)
        startArgs += QLatin1Char(' ') + quoteWindowsArg(argument);

    std::wstring cmdW = cmdPath.toStdWString();
    std::wstring argsW = startArgs.toStdWString();
    std::wstring dirW = nativeWorkDir.toStdWString();

    SHELLEXECUTEINFOW exec{};
    exec.cbSize = sizeof(exec);
    exec.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOZONECHECKS;
    exec.lpFile = cmdW.c_str();
    exec.lpParameters = argsW.c_str();
    exec.lpDirectory = dirW.empty() ? nullptr : dirW.c_str();
    exec.nShow = SW_HIDE;

    if (ShellExecuteExW(&exec)) {
        arachnel::logDiagnostic(QStringLiteral("Windows cmd start %1").arg(nativeProgram));
        if (observeShellGame && shellGameOut) {
            FILETIME created{}, exited{}, kernel{}, user{};
            quint64 createdValue = 0;
            qint64 shellPid = 0;
            if (exec.hProcess) {
                shellPid = GetProcessId(exec.hProcess);
                if (GetProcessTimes(exec.hProcess, &created, &exited, &kernel, &user))
                    createdValue = (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
            }
            *shellGameOut = QSharedPointer<ShellGameLaunch>::create(
                reinterpret_cast<quintptr>(exec.hProcess), shellPid, createdValue, nativeProgram);
            if (processIdOut)
                *processIdOut = 0;
            return true;
        }
        if (exec.hProcess)
            CloseHandle(exec.hProcess);
        if (waitForNewExecutablePid(exeName, nativeProgram, before, processIdOut))
            return true;
        // Single-instance games reuse the already-running exe.
        if (!before.isEmpty() && adoptPid(*before.constBegin(), processIdOut)) {
            arachnel::logDiagnostic(
                QStringLiteral("Windows cmd start reused pid=%1").arg(*before.constBegin()));
            return true;
        }
        arachnel::logDiagnostic(QStringLiteral("Windows cmd start: game pid not seen yet"));
        if (processIdOut)
            *processIdOut = 0;
        return true;
    }

    arachnel::logDiagnostic(
        QStringLiteral("Windows cmd start failed (Win32 %1), trying ShellExecute")
            .arg(GetLastError()));

    QString params;
    for (const QString& argument : launch.arguments) {
        if (!params.isEmpty())
            params += QLatin1Char(' ');
        params += quoteWindowsArg(argument);
    }
    std::wstring fileW = nativeProgram.toStdWString();
    std::wstring paramsW = params.toStdWString();

    SHELLEXECUTEINFOW exeExec{};
    exeExec.cbSize = sizeof(exeExec);
    exeExec.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOZONECHECKS;
    exeExec.lpFile = fileW.c_str();
    exeExec.lpParameters = paramsW.empty() ? nullptr : paramsW.c_str();
    exeExec.lpDirectory = dirW.empty() ? nullptr : dirW.c_str();
    exeExec.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&exeExec) && exeExec.hProcess) {
        arachnel::logDiagnostic(
            QStringLiteral("Windows ShellExecute pid=%1").arg(GetProcessId(exeExec.hProcess)));
        if (adoptWindowsProcess(exeExec.hProcess, processIdOut))
            return true;
    }

    return launchWindowsCreateProcess(nativeProgram, nativeWorkDir, launch.arguments, errorOut,
                                      processIdOut);
}

#endif

} // namespace

ShellGameLaunch::ShellGameLaunch(quintptr shellHandle, qint64 shellPid, quint64 shellCreated,
                                 const QString& program)
    : m_shellHandle(shellHandle), m_shellPid(shellPid), m_shellCreated(shellCreated), m_program(program)
{
}

ShellGameLaunch::~ShellGameLaunch()
{
#if defined(Q_OS_WIN)
    if (m_shellHandle)
        CloseHandle(reinterpret_cast<HANDLE>(m_shellHandle));
#endif
}

bool ShellGameLaunch::shellIsRunning() const
{
#if defined(Q_OS_WIN)
    return canProbeAgain()
           && WaitForSingleObject(reinterpret_cast<HANDLE>(m_shellHandle), 0) == WAIT_TIMEOUT;
#else
    return false;
#endif
}

QString ShellGameLaunch::shellStatusSummary() const
{
#if defined(Q_OS_WIN)
    if (!m_shellHandle)
        return QStringLiteral("shell_status=unavailable");
    HANDLE shell = reinterpret_cast<HANDLE>(m_shellHandle);
    const DWORD wait = WaitForSingleObject(shell, 0);
    if (wait == WAIT_TIMEOUT)
        return QStringLiteral("shell_status=running");
    if (wait == WAIT_OBJECT_0) {
        DWORD code = 0;
        if (GetExitCodeProcess(shell, &code))
            return QStringLiteral("shell_status=exited shell_exit=%1").arg(code);
    }
    return QStringLiteral("shell_status=unavailable winerr=%1").arg(GetLastError());
#else
    return QStringLiteral("shell_status=unavailable");
#endif
}

QString ShellGameLaunch::diagnosticSummary() const
{
    return QStringLiteral("shell_pid=%1 shell_handle=%2 shell_created=%3 probes=%4 "
                          "children=%5 unreadable=%6 path_matches=%7 eligible=%8 reason=%9 winerr=%10 "
                          "seen_children=%11 seen_path_matches=%12 seen_eligible=%13")
        .arg(m_shellPid).arg(m_shellHandle != 0).arg(m_shellCreated != 0).arg(m_probeCount)
        .arg(m_lastChildren).arg(m_lastUnreadable).arg(m_lastPathMatches).arg(m_lastEligible)
        .arg(m_lastReason).arg(m_lastError).arg(m_seenChildren).arg(m_seenPathMatches)
        .arg(m_seenEligible);
}

qint64 ShellGameLaunch::tryAdoptGame()
{
#if defined(Q_OS_WIN)
    ++m_probeCount;
    m_lastProbeWasNoMatch = false;
    m_lastChildren = m_lastUnreadable = m_lastPathMatches = m_lastEligible = 0;
    m_lastError = 0;
    if (m_ambiguous || !m_shellHandle || m_shellPid <= 0 || !m_shellCreated) {
        m_lastReason = m_ambiguous ? QStringLiteral("ambiguous") : QStringLiteral("shell_identity_missing");
        return -1;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        m_lastError = GetLastError();
        m_lastReason = QStringLiteral("snapshot_failed");
        return -1;
    }
    QVector<ShellGameCandidate> candidates;
    const ShellGameMatch match(m_shellPid, m_shellCreated, m_program);
    bool incomplete = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot, &entry)) {
        m_lastError = GetLastError();
        m_lastReason = QStringLiteral("enumeration_failed");
        CloseHandle(snapshot);
        return 0;
    }
    {
        do {
            if (entry.th32ParentProcessID != DWORD(m_shellPid))
                continue;
            ++m_lastChildren;
            ++m_seenChildren;
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                         entry.th32ProcessID);
            if (!process) {
                ++m_lastUnreadable;
                m_lastError = GetLastError();
                m_lastReason = QStringLiteral("child_open_failed");
                incomplete = true;
                continue;
            }
            wchar_t path[MAX_PATH * 4] = {};
            DWORD length = MAX_PATH * 4;
            FILETIME created{}, exited{}, kernel{}, user{};
            const bool imageOk = QueryFullProcessImageNameW(process, 0, path, &length);
            const bool timesOk = imageOk && GetProcessTimes(process, &created, &exited, &kernel, &user);
            if (imageOk && timesOk) {
                ShellGameCandidate candidate{qint64(entry.th32ProcessID), qint64(entry.th32ParentProcessID),
                    (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime,
                    QString::fromWCharArray(path, int(length))};
                if (match.matchesPath(candidate.path)) {
                    ++m_lastPathMatches;
                    ++m_seenPathMatches;
                }
                if (match.uniqueChild({candidate}) > 0) {
                    ++m_lastEligible;
                    ++m_seenEligible;
                }
                candidates.append(candidate);
            } else {
                ++m_lastUnreadable;
                m_lastError = GetLastError();
                m_lastReason = imageOk ? QStringLiteral("child_time_query_failed")
                                       : QStringLiteral("child_image_query_failed");
                incomplete = true;
            }
            CloseHandle(process);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (incomplete)
        return -1;
    const qint64 pid = match.uniqueChild(candidates);
    if (pid < 0) {
        m_ambiguous = true;
        m_lastReason = QStringLiteral("ambiguous");
        return -1;
    }
    if (!pid) {
        m_lastProbeWasNoMatch = true;
        m_lastReason = QStringLiteral("no_match");
        return 0;
    }
    // Revalidate after opening to avoid adopting a recycled PID.
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(pid));
    if (!process) {
        m_lastError = GetLastError();
        m_lastReason = QStringLiteral("reopen_failed");
        return 0;
    }
    FILETIME created{}, exited{}, kernel{}, user{};
    const auto candidate = std::find_if(candidates.cbegin(), candidates.cend(),
                                        [pid](const auto& c) { return c.pid == pid; });
    if (candidate == candidates.cend() || !GetProcessTimes(process, &created, &exited, &kernel, &user)
        || ((quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime) != candidate->created) {
        m_lastReason = QStringLiteral("identity_recheck_failed");
        CloseHandle(process);
        return 0;
    }
    if (!adoptWindowsProcess(process, nullptr)) {
        m_lastReason = QStringLiteral("adoption_failed");
        return 0;
    }
    m_lastReason = QStringLiteral("adopted");
    return pid;
#else
    return 0;
#endif
}

bool ProcessLauncher::launch(const ResolvedLaunch& launch, QString* errorOut, qint64* processIdOut,
                             const QString& logFilePath, bool observeShellGame,
                             QSharedPointer<ShellGameLaunch>* shellGameOut)
{
    if (launch.program.isEmpty()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Executable is not set");
        return false;
    }

    QFileInfo programInfo(launch.program);
    if (!programInfo.exists()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "File not found: %1").arg(launch.program);
        return false;
    }

    QString workDir = launch.workingDirectory;
    if (workDir.isEmpty())
        workDir = programInfo.absolutePath();

    // Some engines (e.g. Tommunism / Super Meat Boy) open UserData/*.log without mkdir.
    QDir().mkpath(workDir + QStringLiteral("/UserData"));

#if defined(Q_OS_WIN)
    Q_UNUSED(logFilePath);
    return launchWindowsDetached(launch, workDir, errorOut, processIdOut, observeShellGame, shellGameOut);
#else
    Q_UNUSED(observeShellGame);
    Q_UNUSED(shellGameOut);
    QProcess process;
    process.setProgram(launch.program);
    process.setArguments(launch.arguments);
    process.setWorkingDirectory(workDir);
    process.setProcessEnvironment(launch.environment);

    const QString capturePath = logFilePath.trimmed();
    const QByteArray captureBytes = capturePath.toUtf8();
    process.setChildProcessModifier([captureBytes]() {
        ::setpgid(0, 0);
        if (!captureBytes.isEmpty()) {
            const int fd = ::open(captureBytes.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                ::dup2(fd, STDOUT_FILENO);
                ::dup2(fd, STDERR_FILENO);
                if (fd > STDERR_FILENO)
                    ::close(fd);
            }
        }
    });

    qint64 processId = 0;
    const bool ok = process.startDetached(&processId);
    if (!ok && errorOut)
        *errorOut = QCoreApplication::translate("Core", "Failed to start process");
    if (ok && processIdOut)
        *processIdOut = processId;
    return ok;
#endif
}

} // namespace arachnel::core
