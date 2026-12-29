#include "torrent_session.h"

#include "torrent_resume_io.h"
#include "torrent_settings.h"
#include "torrent_session_internal.h"

void TorrentSession::pollAlerts()
{
    if (!m_impl || m_polling)
        return;
    m_polling = true;
    Impl* const impl = m_impl.get();
    impl->pruneRetiringHandles();
    QPointer<TorrentSession> guard(this);

    struct TerminalEvent {
        QString jobId;
        QString value;
        quint64 generation;
        bool finished;
    };
    struct ProgressEvent {
        QString jobId;
        lt::torrent_handle handle;
        quint64 generation;
        Impl::ProgressSnapshot snapshot;
    };
    QVector<TerminalEvent> terminalEvents;
    QVector<ProgressEvent> progressEvents;

    const auto jobsForHandle = [impl](const lt::torrent_handle& handle) {
        QStringList jobIds;
        for (auto it = impl->handles.cbegin(); it != impl->handles.cend(); ++it) {
            if (it.value() == handle)
                jobIds.append(it.key());
        }
        return jobIds;
    };

    const auto finishHandle = [this, impl, &terminalEvents, &jobsForHandle](
                                  const lt::torrent_handle& handle, bool finished,
                                  const QString& error = QString()) {
        const QStringList jobIds = jobsForHandle(handle);
        if (jobIds.isEmpty())
            return;
        for (const QString& jobId : jobIds) {
            const QString value = finished ? impl->savePaths.value(jobId) : error;
            const quint64 generation = impl->jobGenerations.value(jobId);
            impl->forgetJob(jobId, true);
            if (finished)
                removeResumeFile(jobId);
            terminalEvents.append({jobId, value, generation, finished});
        }
        // A terminal result releases the torrent, never the downloaded files or partfile.
        if (handle.is_valid() && !impl->hasHandle(handle)) {
            impl->retiringHandles.append(handle);
            impl->session.remove_torrent(handle);
        }
    };

    const auto refreshShutdownRequests = [this, impl](const QStringList& jobIds) {
        if (!m_shuttingDown)
            return;
        for (const QString& jobId : jobIds) {
            const quint64 generation = impl->shutdownResumeRefresh.take(jobId);
            if (generation != 0 && impl->jobGenerations.value(jobId) == generation)
                requestResumeSave(jobId);
        }
    };

    std::vector<lt::alert*> alerts;
    impl->session.pop_alerts(&alerts);
    for (lt::alert* alert : alerts) {
        if (auto* resume = lt::alert_cast<lt::save_resume_data_alert>(alert)) {
            const QStringList jobIds = impl->takeResumeJobs(resume->handle);
            if (!jobIds.isEmpty()) {
                const std::vector<char> buffer = lt::write_resume_data_buf(resume->params);
                if (buffer.empty()) {
                    qWarning("Torrent resume data could not be generated");
                } else {
                    const QByteArray data(buffer.data(), static_cast<qsizetype>(buffer.size()));
                    for (const QString& jobId : jobIds) {
                        if (!writeResumeAtomically(resumeFilePath(jobId), data))
                            qWarning("Torrent resume save could not be committed");
                    }
                }
            }
            refreshShutdownRequests(jobIds);
            continue;
        }
        if (auto* failed = lt::alert_cast<lt::save_resume_data_failed_alert>(alert)) {
            const QStringList jobIds = impl->takeFailedResumeJobs(failed->handle);
            if (!jobIds.isEmpty())
                qWarning("Torrent resume data could not be generated");
            refreshShutdownRequests(jobIds);
            continue;
        }
        if (auto* meta = lt::alert_cast<lt::metadata_received_alert>(alert)) {
            const QStringList jobIds = jobsForHandle(meta->handle);
            for (const QString& jobId : jobIds) {
                if (!impl->pausedJobs.contains(jobId)) {
                    torrent_settings::tuneActiveDownloadHandle(meta->handle);
                    break;
                }
            }
            continue;
        }
        if (auto* failed = lt::alert_cast<lt::torrent_error_alert>(alert)) {
            finishHandle(failed->handle, false, libtorrentErrorMessage(failed->error));
            continue;
        }
        if (auto* finished = lt::alert_cast<lt::torrent_finished_alert>(alert))
            finishHandle(finished->handle, true);
    }

    QVector<lt::torrent_handle> completedHandles;
    for (auto it = impl->handles.cbegin(); it != impl->handles.cend(); ++it) {
        const QString jobId = it.key();
        const lt::torrent_handle handle = it.value();
        if (!handle.is_valid())
            continue;

        const lt::torrent_status status = handle.status();
        const bool paused = impl->pausedJobs.contains(jobId);
        const qint64 total = status.total_wanted;
        const qint64 downloaded = status.total_wanted_done;
        const int progress = total > 0 ? static_cast<int>((downloaded * 100) / total) : 0;
        const QString state = paused ? QStringLiteral("paused") : statusStateLabel(status);
        const int downloadRate = paused ? 0 : static_cast<int>(status.download_rate);

        Impl::ProgressSnapshot snapshot;
        snapshot.progress = progress;
        snapshot.downloaded = downloaded;
        snapshot.total = total;
        snapshot.downloadRate = downloadRate;
        snapshot.peers = status.num_peers;
        snapshot.state = state;
        const auto last = impl->lastProgress.constFind(jobId);
        if (last == impl->lastProgress.cend() || !(last.value() == snapshot)) {
            impl->lastProgress.insert(jobId, snapshot);
            progressEvents.append({jobId, handle, impl->jobGenerations.value(jobId), snapshot});
        }

        if (paused)
            continue;
        kickStalledMetadata(jobId, handle, status, impl->metadataStallSinceMs);
        if (status.state == lt::torrent_status::downloading_metadata) {
            torrent_settings::maintainDownloadHandle(handle, status.num_peers,
                                                     static_cast<int>(status.download_rate));
        } else if (status.state == lt::torrent_status::downloading) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const qint64 lastRefresh = impl->lastPeerRefreshMs.value(jobId, 0);
            if (now - lastRefresh >= 15000) {
                torrent_settings::maintainDownloadHandle(handle, status.num_peers, downloadRate);
                impl->lastPeerRefreshMs.insert(jobId, now);
            }
        }

        if (total > 0 && downloaded >= total
            && (status.state == lt::torrent_status::seeding
                || status.state == lt::torrent_status::finished))
            completedHandles.append(handle);
    }
    for (const lt::torrent_handle& handle : completedHandles)
        finishHandle(handle, true);

    updateIdleTimers();

    // Deliver only events still belonging to the same attempt. Slots may synchronously cancel,
    // retry, stop the session, or enter a nested event loop.
    for (const ProgressEvent& event : progressEvents) {
        if (impl->jobGenerations.value(event.jobId) != event.generation
            || !impl->handles.contains(event.jobId)
            || impl->handles.value(event.jobId) != event.handle)
            continue;
        const auto& s = event.snapshot;
        emit torrentProgress(event.jobId, s.progress, s.downloaded, s.total, s.downloadRate,
                             s.peers, s.state);
        if (!guard)
            return;
        if (m_impl.get() != impl) {
            m_polling = false;
            return;
        }
    }
    for (const TerminalEvent& event : terminalEvents) {
        if (impl->jobGenerations.value(event.jobId) != event.generation
            || impl->handles.contains(event.jobId))
            continue;
        impl->jobGenerations.remove(event.jobId);
        if (event.finished)
            emit torrentFinished(event.jobId, event.value);
        else
            emit torrentFailed(event.jobId, event.value);
        if (!guard)
            return;
        if (m_impl.get() != impl) {
            m_polling = false;
            return;
        }
    }
    m_polling = false;
    if (m_shutdownDeferred) {
        m_shutdownDeferred = false;
        finishShutdown();
    }
}

} // namespace arachnel::core
