#include "plugin_install_queue.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace arachnel::core {

PluginInstallQueue::PluginInstallQueue(Hooks hooks, QObject* parent, int pollMs)
    : QObject(parent)
    , m_hooks(std::move(hooks))
{
    m_timer.setInterval(pollMs);
    connect(&m_timer, &QTimer::timeout, this, &PluginInstallQueue::drain);
}

QString PluginInstallQueue::keyOf(const PluginInstallRequest& request)
{
    return request.pluginId.isEmpty() ? QDir::cleanPath(request.path) : request.pluginId;
}

void PluginInstallQueue::removeOwnedFile(const PluginInstallRequest& request)
{
    if (request.ownsFile)
        QFile::remove(request.path);
}

void PluginInstallQueue::enqueue(PluginInstallRequest request)
{
    if (m_stopped) {
        removeOwnedFile(request);
        return;
    }

    // The store reuses one temp path per plugin and deletes it before the next download.
    if (request.ownsFile) {
        const QFileInfo info(request.path);
        const QString held = QStringLiteral("%1/%2.queued-%3.arach")
                                 .arg(info.absolutePath(), info.completeBaseName())
                                 .arg(++m_serial);
        QFile::remove(held);
        if (QFile::rename(request.path, held))
            request.path = held;
    }

    for (qsizetype i = m_items.size() - 1; i >= 0; --i) {
        const PluginInstallRequest& old = m_items.at(i);
        if (keyOf(old) != keyOf(request))
            continue;
        request.autoUpdate |= old.autoUpdate;
        request.userInitiated |= old.userInitiated;
        request.noticed |= old.noticed;
        if (old.path != request.path)
            removeOwnedFile(old);
        m_items.removeAt(i);
    }
    m_items.append(std::move(request));
    drain();
}

void PluginInstallQueue::discard(const QString& pluginId)
{
    bool removed = false;
    for (qsizetype i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).pluginId != pluginId)
            continue;
        removeOwnedFile(m_items.takeAt(i));
        removed = true;
    }
    if (removed && isEmpty()) {
        m_timer.stop();
        if (m_hooks.drained)
            m_hooks.drained();
    }
}

void PluginInstallQueue::drain()
{
    // install() pumps the event loop, so this can be re-entered.
    if (m_stopped || m_current || m_items.isEmpty())
        return;

    while (!m_stopped && !m_items.isEmpty() && !m_hooks.isBusy()) {
        m_current = m_items.takeFirst();
        const PluginInstallOutcome outcome = m_hooks.install(*m_current);
        PluginInstallRequest done = *m_current;
        m_current.reset();

        if (outcome != PluginInstallOutcome::Busy) {
            removeOwnedFile(done);
            continue;
        }
        const bool superseded =
            m_stopped || std::any_of(m_items.begin(), m_items.end(), [&done](const auto& item) {
                return keyOf(item) == keyOf(done);
            });
        if (superseded)
            removeOwnedFile(done);
        else
            m_items.prepend(done);
        break;
    }

    if (m_stopped)
        return;
    if (m_items.isEmpty()) {
        m_timer.stop();
        if (m_hooks.drained)
            m_hooks.drained();
        return;
    }
    noticePostponed();
    m_timer.start();
}

void PluginInstallQueue::noticePostponed()
{
    if (!m_hooks.isDownloading || !m_hooks.isDownloading())
        return;
    bool notice = false;
    for (PluginInstallRequest& item : m_items) {
        if (!item.userInitiated || item.noticed)
            continue;
        item.noticed = true;
        notice = true;
    }
    if (notice && m_hooks.postponed)
        m_hooks.postponed();
}

void PluginInstallQueue::stop()
{
    m_stopped = true;
    m_timer.stop();
    for (const PluginInstallRequest& item : std::as_const(m_items))
        removeOwnedFile(item);
    m_items.clear();
}

bool PluginInstallQueue::hasAutoUpdate() const
{
    if (m_current && m_current->autoUpdate)
        return true;
    return std::any_of(m_items.begin(), m_items.end(),
                       [](const auto& item) { return item.autoUpdate; });
}

} // namespace arachnel::core
