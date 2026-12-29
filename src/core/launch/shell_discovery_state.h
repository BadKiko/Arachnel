#pragma once

#include <QtGlobal>

namespace arachnel::core {

class ShellDiscoveryState {
public:
    enum class Phase { Idle, Searching, Tracked, Untracked, Exited };
    enum class Action { None, Probe, Adopt, Terminate, Untracked, Exited };
    static constexpr qint64 WindowMs = 5000;
    static constexpr qint64 InitialLimitMs = 15000;

    quint64 begin(qint64 now)
    {
        ++m_generation;
        m_phase = Phase::Searching;
        m_deadline = now + WindowMs;
        m_initialLimit = now + InitialLimitMs;
        m_initialSearch = true;
        m_stopRequested = false;
        m_identityLost = false;
        m_pid = 0;
        return m_generation;
    }
    Action tick(quint64 token, qint64 now) {
        if (token != m_generation || m_phase != Phase::Searching)
            return Action::None;
        Q_UNUSED(now);
        // Always perform one final identity probe before declaring uncertainty.
        return Action::Probe;
    }
    Action afterNoMatch(quint64 token, qint64 now, bool shellRunning, bool cleanNoMatch) {
        if (token != m_generation || m_phase != Phase::Searching)
            return Action::None;
        if (now < m_deadline)
            return Action::None;
        if (m_initialSearch && now < m_initialLimit && shellRunning && cleanNoMatch)
            return Action::None;
        m_phase = Phase::Untracked;
        return Action::Untracked;
    }
    Action result(quint64 token, qint64 pid, bool error) {
        if (token != m_generation || m_phase != Phase::Searching)
            return Action::None;
        if (error) {
            m_phase = Phase::Untracked;
            return Action::Untracked;
        }
        if (pid <= 0)
            return Action::None;
        m_pid = pid;
        m_phase = Phase::Tracked;
        return m_stopRequested ? Action::Terminate : Action::Adopt;
    }
    Action lost(quint64 token, qint64 pid) {
        if (token != m_generation || m_phase != Phase::Tracked || pid != m_pid)
            return Action::None;
        ++m_generation;
        m_phase = Phase::Untracked;
        m_pid = 0;
        m_stopRequested = false;
        m_identityLost = true;
        return Action::Untracked;
    }
    Action noIdentity(quint64 token) {
        if (token != m_generation || m_phase != Phase::Searching)
            return Action::None;
        m_phase = Phase::Untracked;
        return Action::Untracked;
    }
    Action requestStop(qint64 now) {
        if (m_identityLost)
            return Action::None;
        m_stopRequested = true;
        if (m_phase == Phase::Tracked)
            return Action::Terminate;
        if (m_phase == Phase::Untracked) {
            ++m_generation;
            m_deadline = now + WindowMs;
            m_initialSearch = false;
            m_phase = Phase::Searching;
        }
        return m_phase == Phase::Searching ? Action::Probe : Action::None;
    }
    Action retry(qint64 now) {
        if (m_phase != Phase::Untracked || m_identityLost)
            return Action::None;
        ++m_generation;
        m_deadline = now + WindowMs;
        m_initialSearch = false;
        m_stopRequested = false;
        m_phase = Phase::Searching;
        return Action::Probe;
    }
    bool dismiss(quint64 token) {
        if (token != m_generation || m_phase != Phase::Untracked)
            return false;
        ++m_generation;
        m_phase = Phase::Idle;
        m_stopRequested = false;
        return true;
    }
    Action exited(quint64 token, qint64 pid) {
        if (token != m_generation || m_phase != Phase::Tracked || pid != m_pid)
            return Action::None;
        m_phase = Phase::Exited;
        return Action::Exited;
    }
    Phase phase() const { return m_phase; }
    quint64 generation() const { return m_generation; }
    qint64 pid() const { return m_pid; }
    bool identityLost() const { return m_identityLost; }
    bool canRetry(bool shellAvailable) const {
        return m_phase == Phase::Untracked && shellAvailable && !m_identityLost;
    }
private:
    Phase m_phase = Phase::Idle;
    quint64 m_generation = 0;
    qint64 m_deadline = 0;
    qint64 m_initialLimit = 0;
    qint64 m_pid = 0;
    bool m_initialSearch = false;
    bool m_stopRequested = false;
    bool m_identityLost = false;
};

} // namespace arachnel::core
