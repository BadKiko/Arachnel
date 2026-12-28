#pragma once

#include <QDir>
#include <QString>
#include <QVector>

namespace arachnel::core {

struct ShellGameCandidate {
    qint64 pid = 0;
    qint64 parentPid = 0;
    quint64 created = 0;
    QString path;
};

class ShellGameMatch {
public:
    ShellGameMatch(qint64 shellPid, quint64 shellCreated, QString program)
        : m_shellPid(shellPid), m_shellCreated(shellCreated),
          m_program(normalizeWindowsPath(program)) {}

    bool matchesPath(const QString& path) const
    {
        return normalizeWindowsPath(path).compare(m_program, Qt::CaseInsensitive) == 0;
    }

    qint64 uniqueChild(const QVector<ShellGameCandidate>& candidates) const
    {
        if (m_shellPid <= 0 || !m_shellCreated || m_program.isEmpty())
            return 0;
        qint64 found = 0;
        for (const auto& candidate : candidates) {
            if (candidate.pid <= 0 || candidate.parentPid != m_shellPid
                || candidate.created < m_shellCreated || candidate.created == 0
                || !matchesPath(candidate.path))
                continue;
            if (found && found != candidate.pid)
                return -1;
            found = candidate.pid;
        }
        return found;
    }

private:
    static QString normalizeWindowsPath(QString path)
    {
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return QDir::cleanPath(path);
    }

    qint64 m_shellPid;
    quint64 m_shellCreated;
    QString m_program;
};

} // namespace arachnel::core
