#include "trailer_cache.h"
#include "trailer_cache_remux_state.h"
#include "trailer_remux/remux.h"

#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QTemporaryFile>
#include <QThread>
#include <QtConcurrentRun>

#include <atomic>
#include <utility>

namespace arachnel::core {
namespace {
constexpr qsizetype kSnapshotLimit = 16 * 1024 * 1024;
constexpr qint64 kOutputLimit = 32 * 1024 * 1024;
std::atomic_bool reserved{false};
std::atomic_bool working{false};
#ifdef ARACHNEL_CACHE_REMUX_TESTING
std::atomic_uint remuxCalls{0};
std::atomic_bool smallOutput{false};
std::atomic_bool holdResult{false};
std::atomic_bool resultHeld{false};
#endif

struct Artifact {
    ~Artifact() { if (!path.isEmpty()) QFile::remove(path); }
    QString path;
    qint64 size = 0;
};

std::span<const std::uint8_t> asBytes(const QByteArray& data)
{
    return {reinterpret_cast<const std::uint8_t*>(data.constData()), static_cast<std::size_t>(data.size())};
}

std::shared_ptr<Artifact> runRemux(const std::shared_ptr<TrailerCacheRemuxState>& state,
                                   TrailerRemuxSnapshot snapshot, const QString& directory)
{
    auto artifact = std::make_shared<Artifact>();
    TrailerRemuxInput assembled;
    if (state->cancelled.load() || !assembleTrailerRemuxInput(snapshot, assembled))
        return artifact;
    snapshot = {};
    trailer_remux::Input input;
    input.video = asBytes(assembled.video);
    input.audio = asBytes(assembled.audio);
    input.audioExpected = !assembled.audio.isEmpty();
    input.durationUs = assembled.durationUs;
    input.maxOutputBytes = kOutputLimit;
#ifdef ARACHNEL_CACHE_REMUX_TESTING
    if (smallOutput.exchange(false))
        input.maxOutputBytes = 1;
    remuxCalls.fetch_add(1);
#endif
    const auto result = trailer_remux::remux(input, &state->cancelled);
    if (state->cancelled.load() || result.error != trailer_remux::Error::None || result.mp4.empty())
        return artifact;

    QTemporaryFile file(directory + QStringLiteral("/remux-work-XXXXXX"));
    if (!file.open())
        return artifact;
    // Keep ownership in Artifact so a discarded or abandoned future removes the staging file.
    artifact->path = file.fileName();
    file.setAutoRemove(false);
    const auto size = static_cast<qint64>(result.mp4.size());
    qint64 written = 0;
    while (written < size && !state->cancelled.load()) {
        const qint64 count = qMin<qint64>(1024 * 1024, size - written);
        const qint64 n = file.write(reinterpret_cast<const char*>(result.mp4.data()) + written, count);
        if (n != count)
            break;
        written += n;
    }
    const bool ok = written == size && !state->cancelled.load() && file.flush();
    file.close();
#ifdef ARACHNEL_CACHE_REMUX_TESTING
    if (ok && holdResult.exchange(false)) {
        resultHeld.store(true);
        while (resultHeld.load() && !state->cancelled.load())
            QThread::msleep(1);
        resultHeld.store(false);
    }
#endif
    if (ok && !state->cancelled.load())
        artifact->size = size;
    return artifact;
}
} // namespace

#ifdef ARACHNEL_CACHE_REMUX_TESTING
unsigned trailerCacheRemuxCallsForTest()
{
    return remuxCalls.load();
}

void trailerCacheFailNextRemuxForTest()
{
    smallOutput.store(true);
}

void trailerCacheHoldResultForTest()
{
    holdResult.store(true);
}

bool trailerCacheResultHeldForTest()
{
    return resultHeld.load();
}

void trailerCacheReleaseResultForTest()
{
    resultHeld.store(false);
}

bool trailerCacheReservedForTest()
{
    return reserved.load();
}
#endif

TrailerCacheRemuxState::~TrailerCacheRemuxState()
{
    working.store(false);
    reserved.store(false);
}

bool trailerRemuxWorking()
{
    return working.load();
}

std::shared_ptr<TrailerCacheRemuxState> makeTrailerCacheRemuxState()
{
    bool expected = false;
    if (!reserved.compare_exchange_strong(expected, true))
        return {};
    try {
        return std::make_shared<TrailerCacheRemuxState>();
    } catch (...) {
        reserved.store(false);
        return {};
    }
}

void captureTrailerRemuxFile(TrailerCacheRemuxState& state, const QString& name, const QByteArray& bytes)
{
    if (!state.supported)
        return;
    if (bytes.size() > kSnapshotLimit - state.bytes) {
        state.supported = false;
        state.snapshot.files.clear();
        return;
    }
    state.bytes += bytes.size();
    state.snapshot.files.insert(name, bytes);
}

bool TrailerCache::startRemux(const QString& remoteUrl)
{
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || !it->remux || !it->remux->supported || !trimToBudget(kOutputLimit))
        return false;
    const quint64 generation = it->generation;
    const auto state = it->remux;
    TrailerRemuxSnapshot snapshot = std::move(state->snapshot);
    it->remuxRunning = true;
    working.store(true);
    auto* watcher = new QFutureWatcher<std::shared_ptr<Artifact>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, state, remoteUrl, generation]() {
        const auto artifact = watcher->result();
        watcher->deleteLater();
        auto current = m_hls.find(remoteUrl);
        if (current == m_hls.end() || current->generation != generation || state->cancelled.load())
            return;
        QString path = current->dir + QStringLiteral("/master.m3u8");
        const QString output = current->dir + QStringLiteral("/remux.mp4");
        if (artifact && artifact->size > 0 && trimToBudget()
            && QFile::rename(artifact->path, output)) {
            path = output;
            artifact->path.clear();
        }
        completeHls(remoteUrl, path);
    });
    watcher->setFuture(QtConcurrent::run([state, snapshot = std::move(snapshot), root = cacheDir()]() mutable {
        try {
            return runRemux(state, std::move(snapshot), root);
        } catch (...) {
            return std::shared_ptr<Artifact>();
        }
    }));
    return true;
}

} // namespace arachnel::core
