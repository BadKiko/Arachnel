#include "trailer_cache.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

#include <climits>

namespace arachnel::core {
namespace {
constexpr qint64 kMaxHlsBytes = 160LL * 1024 * 1024;
constexpr int kHlsParallel = 8;
constexpr int kTargetHeight = 720;

QString attribute(const QString& line, const QString& name)
{
    const QRegularExpression re(QStringLiteral("(?:^|[:,])") + QRegularExpression::escape(name)
                                + QStringLiteral("=(\"([^\"]*)\"|([^,]*))"));
    const QRegularExpressionMatch m = re.match(line);
    if (!m.hasMatch())
        return {};
    return m.captured(2).isEmpty() ? m.captured(3) : m.captured(2);
}

QString masterDirPath(const QUrl& masterUrl)
{
    const QString path = masterUrl.path();
    return path.left(path.lastIndexOf(QLatin1Char('/')) + 1);
}

// The file's place under the master playlist's folder; empty when it would leave that folder.
QString relativeToMaster(const QUrl& masterUrl, const QUrl& playlistUrl, const QString& uri)
{
    const QUrl resolved = playlistUrl.resolved(QUrl(uri));
    if (resolved.host() != masterUrl.host() || resolved.scheme() != masterUrl.scheme())
        return {};
    const QString base = masterDirPath(masterUrl);
    const QString path = QDir::cleanPath(resolved.path());
    if (!path.startsWith(base))
        return {};
    const QString rel = path.mid(base.size());
    if (rel.isEmpty() || rel.contains(QStringLiteral("..")) || rel.contains(QLatin1Char(':'))
        || rel.contains(QLatin1Char('\\')))
        return {};
    return rel;
}

} // namespace

// ---------- HLS ----------

void TrailerCache::startHls(const QString& remoteUrl)
{
    HlsJob job;
    job.remoteUrl = remoteUrl;
    job.generation = ++m_nextHlsGeneration;
    job.waiters.insert(remoteUrl);
    job.masterUrl = QUrl(remoteUrl);
    job.dir = hlsDirFor(remoteUrl);
    QDir(job.dir).removeRecursively();
    m_hls.insert(remoteUrl, job);

    QNetworkReply* reply = get(job.masterUrl);
    reply->setProperty("remoteUrl", remoteUrl);
    reply->setProperty("hlsGeneration", QVariant::fromValue(job.generation));
    m_hls[remoteUrl].replies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { handleHlsMaster(reply); });
}

void TrailerCache::handleHlsMaster(QNetworkReply* reply)
{
    const QString remoteUrl = reply->property("remoteUrl").toString();
    const quint64 generation = reply->property("hlsGeneration").toULongLong();
    reply->deleteLater();
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || it->generation != generation)
        return;
    if (reply->error() != QNetworkReply::NoError) {
        failHls(remoteUrl);
        return;
    }

    // One video variant (the tallest up to 720p, else the smallest) and the default audio.
    const QStringList lines = QString::fromUtf8(reply->readAll()).split(QLatin1Char('\n'));
    QString bestInf, bestUri, smallestInf, smallestUri;
    QStringList audioRenditions;
    int bestHeight = 0, smallestHeight = INT_MAX;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.startsWith(QStringLiteral("#EXT-X-MEDIA:"))
            && attribute(line, QStringLiteral("TYPE")) == QStringLiteral("AUDIO")) {
            audioRenditions.append(line);
        } else if (line.startsWith(QStringLiteral("#EXT-X-STREAM-INF:"))) {
            QString uri;
            for (int j = i + 1; j < lines.size(); ++j) {
                const QString next = lines.at(j).trimmed();
                if (next.isEmpty() || next.startsWith(QLatin1Char('#')))
                    continue;
                uri = next;
                break;
            }
            if (uri.isEmpty())
                continue;
            const QString res = attribute(line, QStringLiteral("RESOLUTION"));
            const int height = res.section(QLatin1Char('x'), 1, 1).toInt();
            if (height <= kTargetHeight && height > bestHeight) {
                bestHeight = height;
                bestInf = line;
                bestUri = uri;
            }
            if (height < smallestHeight) {
                smallestHeight = height;
                smallestInf = line;
                smallestUri = uri;
            }
        }
    }
    if (bestUri.isEmpty()) {
        bestInf = smallestInf;
        bestUri = smallestUri;
    }
    if (bestUri.isEmpty()) {
        failHls(remoteUrl);
        return;
    }

    const QString selectedGroup = attribute(bestInf, QStringLiteral("AUDIO"));
    QString audioUri;
    bool foundAudio = false;
    bool foundDefault = false;
    if (!selectedGroup.isEmpty()) {
        for (const QString& rendition : audioRenditions) {
            if (attribute(rendition, QStringLiteral("GROUP-ID")) != selectedGroup)
                continue;
            const bool isDefault = attribute(rendition, QStringLiteral("DEFAULT")) == QStringLiteral("YES");
            if (!foundAudio || (isDefault && !foundDefault)) {
                audioUri = attribute(rendition, QStringLiteral("URI"));
                foundAudio = true;
                foundDefault = isDefault;
            }
        }
    }

    it->variantInf = bestInf;
    it->variantUri = bestUri;
    it->audioUri = audioUri;
    it->playlistsPending = audioUri.isEmpty() ? 1 : 2;

    const auto fetchPlaylist = [this, remoteUrl, generation, master = it->masterUrl](const QString& uri,
                                                                                    const QString& localName) {
        QNetworkReply* r = get(master.resolved(QUrl(uri)));
        r->setProperty("remoteUrl", remoteUrl);
        r->setProperty("hlsGeneration", QVariant::fromValue(generation));
        m_hls[remoteUrl].replies.append(r);
        connect(r, &QNetworkReply::finished, this,
                [this, r, localName, uri]() { handleHlsPlaylist(r, localName, uri); });
    };
    fetchPlaylist(bestUri, QStringLiteral("video.m3u8"));
    if (!audioUri.isEmpty())
        fetchPlaylist(audioUri, QStringLiteral("audio.m3u8"));
}

void TrailerCache::handleHlsPlaylist(QNetworkReply* reply, const QString& localName,
                                     const QString& relUri)
{
    const QString remoteUrl = reply->property("remoteUrl").toString();
    const quint64 generation = reply->property("hlsGeneration").toULongLong();
    reply->deleteLater();
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || it->generation != generation || it->failed)
        return;
    if (reply->error() != QNetworkReply::NoError) {
        failHls(remoteUrl);
        return;
    }

    // Rewrite every URI to its path under the master's folder, and collect the files.
    const QUrl playlistUrl = it->masterUrl.resolved(QUrl(relUri));
    QStringList out;
    static const QRegularExpression mapUri(QStringLiteral("URI=\"([^\"]*)\""));
    for (const QString& raw : QString::fromUtf8(reply->readAll()).split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.startsWith(QStringLiteral("#EXT-X-MAP:"))) {
            const QRegularExpressionMatch m = mapUri.match(line);
            const QString rel = m.hasMatch() ? relativeToMaster(it->masterUrl, playlistUrl, m.captured(1))
                                             : QString();
            if (rel.isEmpty()) {
                failHls(remoteUrl);
                return;
            }
            it->files.append(rel);
            out.append(QString(line).replace(m.captured(1), rel));
        } else if (line.startsWith(QStringLiteral("#EXT-X-KEY"))) {
            failHls(remoteUrl);   // encrypted: not ours to handle
            return;
        } else if (!line.isEmpty() && !line.startsWith(QLatin1Char('#'))) {
            const QString rel = relativeToMaster(it->masterUrl, playlistUrl, line);
            if (rel.isEmpty()) {
                failHls(remoteUrl);
                return;
            }
            it->files.append(rel);
            out.append(rel);
        } else {
            out.append(line);
        }
    }

    QDir().mkpath(it->dir);
    QFile file(it->dir + QLatin1Char('/') + localName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(out.join(QLatin1Char('\n')).toUtf8()) < 0) {
        failHls(remoteUrl);
        return;
    }
    file.close();

    if (--it->playlistsPending == 0) {
        it->files.removeDuplicates();
        pumpHls(remoteUrl);
    }
}

void TrailerCache::pumpHls(const QString& remoteUrl)
{
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || it->failed)
        return;
    if (it->done == it->files.size()) {
        finishHls(remoteUrl);
        return;
    }
    while (it->running < kHlsParallel && it->next < it->files.size()) {
        const QString rel = it->files.at(it->next++);
        ++it->running;
        QUrl url = it->masterUrl.resolved(QUrl(rel));
        QNetworkReply* reply = get(url);
        reply->setProperty("remoteUrl", remoteUrl);
        reply->setProperty("hlsGeneration", QVariant::fromValue(it->generation));
        it->replies.append(reply);
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, rel]() { handleHlsFile(reply, rel); });
    }
}

void TrailerCache::handleHlsFile(QNetworkReply* reply, const QString& relPath)
{
    const QString remoteUrl = reply->property("remoteUrl").toString();
    const quint64 generation = reply->property("hlsGeneration").toULongLong();
    reply->deleteLater();
    auto it = m_hls.find(remoteUrl);
    if (it == m_hls.end() || it->generation != generation || it->failed)
        return;
    --it->running;
    const bool ok = reply->error() == QNetworkReply::NoError
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400;
    const QByteArray payload = ok ? reply->readAll() : QByteArray();
    it->bytes += payload.size();
    if (payload.isEmpty() || it->bytes > kMaxHlsBytes) {
        failHls(remoteUrl);
        return;
    }

    const QString path = it->dir + QLatin1Char('/') + relPath;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(payload) != payload.size()) {
        failHls(remoteUrl);
        return;
    }
    file.close();

    ++it->done;
    const double fraction = double(it->done) / double(qMax(1, int(it->files.size())));
    const QSet<QString> waiters = it->waiters;
    for (const QString& waiter : waiters) {
        const auto active = m_hls.constFind(remoteUrl);
        if (active == m_hls.cend() || active->generation != generation)
            break;
        emit progress(waiter, fraction);
    }
    const auto current = m_hls.constFind(remoteUrl);
    if (current != m_hls.cend() && current->generation == generation)
        pumpHls(remoteUrl);
}

void TrailerCache::finishHls(const QString& remoteUrl)
{
    const HlsJob job = m_hls.take(remoteUrl);
    for (const QString& waiter : job.waiters)
        m_inFlight.remove(waiter);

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
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(master.join(QLatin1Char('\n')).toUtf8() + '\n') < 0) {
        QDir(job.dir).removeRecursively();
        for (const QString& waiter : job.waiters)
            emit failed(waiter);
        return;
    }
    file.close();
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        QDir(job.dir).removeRecursively();
        for (const QString& waiter : job.waiters)
            emit failed(waiter);
        return;
    }
    trimToBudget();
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
