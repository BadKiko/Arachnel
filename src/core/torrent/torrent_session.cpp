#include "torrent_session.h"

#include "torrent_settings.h"

#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
#include <QTemporaryDir>
#endif

#include <chrono>

#include "torrent_session_internal.h"

#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
namespace {
QString testResumeDirectory;
}

void TorrentSession::setTestResumeDirectory(const QTemporaryDir& directory)
{
    if (!directory.isValid())
        qFatal("Torrent test resume directory must be a valid temporary directory");
    testResumeDirectory = directory.path();
}
#endif

TorrentSession::TorrentSession(QObject* parent)
    : QObject(parent)
    , m_impl(std::make_unique<Impl>())
    , m_available(true)
{
    torrent_settings::applySessionDefaults(m_impl->session);
    QDir().mkpath(resumeDirectory());

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(500);
    connect(m_pollTimer, &QTimer::timeout, this, &TorrentSession::pollAlerts);

    m_resumeTimer = new QTimer(this);
    m_resumeTimer->setInterval(30000);
    connect(m_resumeTimer, &QTimer::timeout, this, &TorrentSession::saveAllResumeData);
}

void TorrentSession::updateIdleTimers()
{
    const bool active = m_impl && !m_shuttingDown && !m_impl->handles.isEmpty();
    if (m_pollTimer) {
        if (active && !m_pollTimer->isActive())
            m_pollTimer->start();
        else if (!active && m_pollTimer->isActive())
            m_pollTimer->stop();
    }
    if (m_resumeTimer) {
        if (active && !m_resumeTimer->isActive())
            m_resumeTimer->start();
        else if (!active && m_resumeTimer->isActive())
            m_resumeTimer->stop();
    }
}

TorrentSession::~TorrentSession()
{
    shutdown();
}

void TorrentSession::shutdown()
{
    if (!m_impl || m_shuttingDown)
        return;

    m_shuttingDown = true;
    updateIdleTimers();
    if (m_polling) {
        m_shutdownDeferred = true;
        return;
    }
    finishShutdown();
}

void TorrentSession::finishShutdown()
{
    if (!m_impl)
        return;
    QPointer<TorrentSession> guard(this);
    flushResumeData();
    if (!guard)
        return;

    m_impl.reset();
    m_available = false;
}

QString TorrentSession::resumeDirectory()
{
#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
    if (testResumeDirectory.isEmpty() || !QDir(testResumeDirectory).exists())
        qFatal("Torrent test resume directory must be set to an existing temporary directory");
    return testResumeDirectory;
#else
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                        + QStringLiteral("/torrent_resume");
    QDir().mkpath(dir);
    return dir;
#endif
}

QString TorrentSession::resumeFilePath(const QString& jobId) const
{
    return resumeDirectory() + QLatin1Char('/') + jobId + QStringLiteral(".resume");
}

void TorrentSession::requestResumeSave(const QString& jobId)
{
    if (!m_impl)
        return;
    const lt::torrent_handle handle = m_impl->handles.value(jobId);
    const quint64 generation = m_impl->jobGenerations.value(jobId);
    if (!handle.is_valid() || generation == 0)
        return;
    const auto existing = m_impl->pendingResume.constFind(jobId);
    if (existing != m_impl->pendingResume.cend() && existing->handle == handle
        && existing->generation == generation)
        return;
    m_impl->pendingResume.remove(jobId);
    bool alreadyRequested = false;
    for (auto it = m_impl->pendingResume.cbegin(); it != m_impl->pendingResume.cend(); ++it) {
        if (it->handle == handle) {
            alreadyRequested = true;
            break;
        }
    }
    m_impl->pendingResume.insert(jobId, {handle, generation});
    if (!alreadyRequested) {
#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
        ++m_testResumeRequests;
#endif
        handle.save_resume_data(lt::torrent_handle::save_info_dict);
    }
}

void TorrentSession::saveAllResumeData()
{
    if (!m_impl)
        return;
    for (auto it = m_impl->handles.constBegin(); it != m_impl->handles.constEnd(); ++it)
        requestResumeSave(it.key());
}

void TorrentSession::flushResumeData()
{
    if (!m_impl || m_flushingResume)
        return;

    if (m_shuttingDown) {
        // An older periodic request may predate the final shutdown snapshot.
        for (auto it = m_impl->pendingResume.cbegin(); it != m_impl->pendingResume.cend(); ++it) {
            if (m_impl->jobGenerations.value(it.key()) == it->generation)
                m_impl->shutdownResumeRefresh.insert(it.key(), it->generation);
        }
    }
    saveAllResumeData();
    // Outside shutdown the normal poll timer processes the requests asynchronously.
    if (!m_shuttingDown)
        return;

    m_flushingResume = true;
    QPointer<TorrentSession> guard(this);
    QElapsedTimer elapsed;
    elapsed.start();
#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
    const int waitBudgetMs = m_impl->testResumeWaitMs;
#else
    constexpr int waitBudgetMs = 2000;
#endif
    while (m_impl) {
        pollAlerts();
        if (!guard)
            return;
        if (!m_impl)
            break;
        if (m_impl->pendingResume.isEmpty())
            break;
        const qint64 remaining = waitBudgetMs - elapsed.elapsed();
        if (remaining <= 0)
            break;
        m_impl->session.wait_for_alert(std::chrono::milliseconds(remaining));
    }
    if (m_impl && !m_impl->pendingResume.isEmpty())
        qWarning("Torrent resume save did not finish before shutdown");
    m_flushingResume = false;
}

void TorrentSession::removeResumeFile(const QString& jobId)
{
    QFile::remove(resumeFilePath(jobId));
}

bool TorrentSession::addJob(const QString& jobId, const QString& magnetUri, const QString& savePath)
{
    if (!m_impl || m_shuttingDown)
        return false;

    if (m_impl->handles.contains(jobId)) {
        torrent_settings::tuneActiveDownloadHandle(m_impl->handles.value(jobId));
        updateIdleTimers();
        return true;
    }

    // Invalidate a terminal notification queued for a previous attempt, even if this add fails.
    m_impl->jobGenerations.remove(jobId);

    if (!QDir().mkpath(savePath))
        return false;

    lt::error_code ec;
    lt::add_torrent_params params;
    bool usedResume = false;

    const QString resumePath = resumeFilePath(jobId);
    if (QFile::exists(resumePath)) {
        QFile file(resumePath);
        if (file.open(QIODevice::ReadOnly)) {
            const QByteArray data = file.readAll();
            params = lt::read_resume_data(
                lt::span<char const>(data.constData(), data.size()), ec);
            usedResume = !ec;
        }
    }

    if (!usedResume) {
        if (magnetUri.isEmpty()) {
            emit torrentFailed(jobId,
                               QCoreApplication::translate("Core", "No download link"));
            return false;
        }
        params = lt::parse_magnet_uri(magnetUri.toStdString(), ec);
        if (ec) {
            emit torrentFailed(jobId, libtorrentErrorMessage(ec));
            return false;
        }
    }

    torrent_settings::prepareDownloadParams(params, usedResume);

    params.save_path = savePath.toStdString();

    // Reject duplicate hashes before libtorrent can merge them into an existing handle.
    for (auto it = m_impl->handles.cbegin(); it != m_impl->handles.cend(); ++it) {
        if (!it.value().is_valid())
            continue;
        const auto hashes = it.value().info_hashes();
        if ((hashes.has_v1() && params.info_hashes.has_v1()
             && hashes.v1 == params.info_hashes.v1)
            || (hashes.has_v2() && params.info_hashes.has_v2()
                && hashes.v2 == params.info_hashes.v2))
            return false;
    }

    const lt::torrent_handle handle = m_impl->session.add_torrent(params, ec);
    if (ec) {
        emit torrentFailed(jobId, libtorrentErrorMessage(ec));
        return false;
    }

    m_impl->pruneRetiringHandles();
    for (const lt::torrent_handle& retiring : m_impl->retiringHandles) {
        if (retiring == handle)
            return false;
    }

    // Pause and storage belong to the handle, so one handle cannot represent two jobs.
    if (m_impl->hasHandle(handle))
        return false;

    torrent_settings::tuneActiveDownloadHandle(handle);
    m_impl->metadataStallSinceMs.remove(jobId);
    m_impl->handles.insert(jobId, handle);
    m_impl->jobGenerations.insert(jobId, ++m_impl->nextJobGeneration);
    m_impl->savePaths.insert(jobId, savePath);
    m_impl->magnetUris.insert(jobId, magnetUri);
    updateIdleTimers();
    return true;
}

void TorrentSession::cancel(const QString& jobId, bool deleteFiles)
{
    if (!m_impl)
        return;

    const lt::torrent_handle handle = m_impl->handles.value(jobId);
    m_impl->forgetJob(jobId);

    removeResumeFile(jobId);

    if (handle.is_valid() && !m_impl->hasHandle(handle)) {
        m_impl->retiringHandles.append(handle);
        if (deleteFiles)
            m_impl->session.remove_torrent(handle, lt::session::delete_files);
        else
            m_impl->session.remove_torrent(handle);
    }
    updateIdleTimers();
}

void TorrentSession::setPaused(const QString& jobId, bool paused)
{
    if (!m_impl)
        return;

    const lt::torrent_handle handle = m_impl->handles.value(jobId);
    if (!handle.is_valid())
        return;

    if (paused) {
        handle.unset_flags(lt::torrent_flags::auto_managed);
        handle.pause();
        m_impl->pausedJobs.insert(jobId);
    } else {
        torrent_settings::tuneActiveDownloadHandle(handle);
        m_impl->pausedJobs.remove(jobId);
        m_impl->metadataStallSinceMs.remove(jobId);
    }
    requestResumeSave(jobId);
}

bool TorrentSession::isPaused(const QString& jobId) const
{
    return m_impl && m_impl->pausedJobs.contains(jobId);
}


} // namespace arachnel::core
