#include "trailer_cache.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

#include <utility>

namespace arachnel::core {

namespace {
constexpr qint64 kMaxTrailerBytes = 40LL * 1024 * 1024;   // a store "highlight" is a few MB
constexpr qint64 kCacheBudgetBytes = 512LL * 1024 * 1024;

bool isHttpUrl(const QString& url)
{
    return url.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || url.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
}

// DASH: a manifest, not a file. Saving it would leave a broken ".mp4"; it streams instead.
bool isDash(const QString& url)
{
    return QUrl(url).path().endsWith(QStringLiteral(".mpd"), Qt::CaseInsensitive);
}

qint64 entrySize(const QFileInfo& info)
{
    if (!info.isDir())
        return info.size();
    qint64 total = 0;
    QDirIterator it(info.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}
} // namespace

TrailerCache::TrailerCache(QObject* parent, QString cacheDirectory)
    : QObject(parent)
    , m_cacheDirectory(std::move(cacheDirectory))
    , m_network(new QNetworkAccessManager(this))
{
}

bool TrailerCache::isHls(const QString& url)
{
    return QUrl(url).path().endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive);
}

QString TrailerCache::cacheDir() const
{
    if (!m_cacheDirectory.isEmpty())
        return m_cacheDirectory;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/trailer-cache");
}

QString TrailerCache::filePathFor(const QString& remoteUrl) const
{
    const QByteArray hash =
        QCryptographicHash::hash(remoteUrl.toUtf8(), QCryptographicHash::Sha1).toHex();
    const bool webm = QUrl(remoteUrl).path().endsWith(QStringLiteral(".webm"), Qt::CaseInsensitive);
    return cacheDir() + QLatin1Char('/') + QString::fromLatin1(hash)
        + (webm ? QStringLiteral(".webm") : QStringLiteral(".mp4"));
}

QString TrailerCache::hlsDirFor(const QString& remoteUrl) const
{
    // The token in the query changes; the trailer behind the path does not.
    QUrl url(remoteUrl);
    url.setQuery(QString());
    const QByteArray hash =
        QCryptographicHash::hash(url.toString().toUtf8(), QCryptographicHash::Sha1).toHex();
    return cacheDir() + QStringLiteral("/hls-") + QString::fromLatin1(hash);
}

QString TrailerCache::localUrlFor(const QString& remoteUrl) const
{
    if (!isHttpUrl(remoteUrl) || isDash(remoteUrl))
        return {};
    // The master playlist is written last, so its presence means every piece is there.
    const QString path = isHls(remoteUrl) ? hlsDirFor(remoteUrl) + QStringLiteral("/master.m3u8")
                                          : filePathFor(remoteUrl);
    return QFileInfo(path).size() > 0 ? QUrl::fromLocalFile(path).toString() : QString();
}

QNetworkReply* TrailerCache::get(const QUrl& url)
{
    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Arachnel/0.1"));
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    return m_network->get(request);
}

void TrailerCache::prefetch(const QString& remoteUrl)
{
    if (!isHttpUrl(remoteUrl) || isDash(remoteUrl) || m_inFlight.contains(remoteUrl)
        || !localUrlFor(remoteUrl).isEmpty())
        return;

    m_inFlight.insert(remoteUrl);
    if (isHls(remoteUrl)) {
        const QString dir = hlsDirFor(remoteUrl);
        for (auto it = m_hls.begin(); it != m_hls.end(); ++it) {
            if (it->dir == dir) {
                it->waiters.insert(remoteUrl);
                return;
            }
        }
        startHls(remoteUrl);
        return;
    }

    QNetworkReply* reply = get(QUrl(remoteUrl));
    reply->setProperty("remoteUrl", remoteUrl);
    // Refuse anything unexpectedly large before it fills memory and disk.
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        if (received > kMaxTrailerBytes || total > kMaxTrailerBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { handleFinished(reply); });
}

void TrailerCache::discard(const QString& remoteUrl)
{
    if (!isHttpUrl(remoteUrl) || isDash(remoteUrl))
        return;
    if (!isHls(remoteUrl)) {
        if (!m_inFlight.contains(remoteUrl))
            QFile::remove(filePathFor(remoteUrl));
        return;
    }
    const QString dir = hlsDirFor(remoteUrl);
    for (auto it = m_hls.begin(); it != m_hls.end(); ++it) {
        if (it->dir != dir)
            continue;
        const HlsJob job = it.value();
        m_hls.erase(it);
        for (const QString& waiter : job.waiters)
            m_inFlight.remove(waiter);
        for (const auto& reply : job.replies) {
            if (reply)
                reply->abort();
        }
        break;
    }
    // The master goes first: without it a partly removed folder no longer counts as cached.
    QFile::remove(dir + QStringLiteral("/master.m3u8"));
    QDir(dir).removeRecursively();
}

void TrailerCache::handleFinished(QNetworkReply* reply)
{
    const QString remoteUrl = reply->property("remoteUrl").toString();
    m_inFlight.remove(remoteUrl);
    const bool ok = reply->error() == QNetworkReply::NoError
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400;
    const QByteArray payload = ok ? reply->readAll() : QByteArray();
    reply->deleteLater();
    if (payload.isEmpty()) {
        emit failed(remoteUrl);
        return;
    }

    QDir().mkpath(cacheDir());
    const QString path = filePathFor(remoteUrl);
    // Write beside, then rename: a half-written file must never look like a finished clip.
    const QString tmp = path + QStringLiteral(".part");
    QFile file(tmp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit failed(remoteUrl);
        return;
    }
    const bool written = file.write(payload) == payload.size();
    file.close();
    if (!written) {
        QFile::remove(tmp);
        emit failed(remoteUrl);
        return;
    }
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        QFile::remove(tmp);
        emit failed(remoteUrl);
        return;
    }
    trimToBudget();
    emit ready(remoteUrl, QUrl::fromLocalFile(path).toString());
}

void TrailerCache::trimToBudget()
{
    const QFileInfoList entries =
        QDir(cacheDir()).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    QList<qint64> sizes;
    qint64 total = 0;
    for (const QFileInfo& f : entries) {
        sizes.append(entrySize(f));
        total += sizes.last();
    }
    // Newest first: drop from the old end until it fits (the newest trailer always stays).
    for (int i = static_cast<int>(entries.size()) - 1; i > 0 && total > kCacheBudgetBytes; --i) {
        const QFileInfo& f = entries.at(i);
        if (f.isDir()) {
            bool busy = false;
            for (const HlsJob& job : std::as_const(m_hls))
                busy = busy || job.dir == f.absoluteFilePath();
            if (busy)
                continue;
            QDir(f.absoluteFilePath()).removeRecursively();
        } else {
            QFile::remove(f.absoluteFilePath());
        }
        total -= sizes.at(i);
    }
}

} // namespace arachnel::core
