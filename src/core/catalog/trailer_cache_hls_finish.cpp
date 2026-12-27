#include "trailer_cache.h"

#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
#include "trailer_cache_remux_state.h"
#endif

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QRegularExpression>

namespace arachnel::core {

void TrailerCache::finishHls(const QString& remoteUrl)
{
    const auto current = m_hls.constFind(remoteUrl);
    if (current == m_hls.cend())
        return;
    const HlsJob job = current.value();

    QStringList master{QStringLiteral("#EXTM3U"), QStringLiteral("#EXT-X-VERSION:7"),
                       QStringLiteral("#EXT-X-INDEPENDENT-SEGMENTS")};
    QString inf = job.variantInf;
    if (!job.audioUri.isEmpty()) {
        master.append(QStringLiteral("#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio\",NAME=\"Default\","
                                     "AUTOSELECT=YES,DEFAULT=YES,URI=\"audio.m3u8\""));
        static const QRegularExpression audioGroup(QStringLiteral("(?<=[,:])AUDIO=\"[^\"]*\""));
        inf.replace(audioGroup, QStringLiteral("AUDIO=\"audio\""));
    } else {
        // No external rendition: the selected audio is in the variant, or the group is absent.
        static const QRegularExpression firstAudio(QStringLiteral("(?<=:)AUDIO=\"[^\"]*\",?"));
        static const QRegularExpression laterAudio(QStringLiteral(",AUDIO=\"[^\"]*\""));
        inf.remove(firstAudio);
        inf.remove(laterAudio);
    }
    master.append(inf);
    master.append(QStringLiteral("video.m3u8"));

    const QString path = job.dir + QStringLiteral("/master.m3u8");
    const QString tmp = path + QStringLiteral(".part");
    QFile file(tmp);
    const QByteArray bytes = master.join(QLatin1Char('\n')).toUtf8() + '\n';
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(bytes) != bytes.size()) {
        failHls(remoteUrl);
        return;
    }
    file.close();
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        failHls(remoteUrl);
        return;
    }
#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
    if (startRemux(remoteUrl))
        return;
#endif
    completeHls(remoteUrl, path);
}

void TrailerCache::completeHls(const QString& remoteUrl, const QString& path)
{
    // Keep this directory busy while trimming, including when a staging file is newer.
    trimToBudget();
    const HlsJob job = m_hls.take(remoteUrl);
    for (const QString& waiter : job.waiters)
        m_inFlight.remove(waiter);
    for (const QString& waiter : job.waiters) {
        if (!QFileInfo::exists(path))
            break;
        emit ready(waiter, QUrl::fromLocalFile(path).toString());
    }
}

void TrailerCache::failHls(const QString& remoteUrl)
{
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || it->failed)
        return;
    const HlsJob job = it.value();
    m_hls.erase(it);
#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
    if (job.remux)
        job.remux->cancelled.store(true);
#endif
    for (const QString& waiter : job.waiters)
        m_inFlight.remove(waiter);
    for (const auto& reply : job.replies) {
        if (reply)
            reply->abort();
    }
    QDir(job.dir).removeRecursively();
    for (const QString& waiter : job.waiters)
        emit failed(waiter);
}

} // namespace arachnel::core
