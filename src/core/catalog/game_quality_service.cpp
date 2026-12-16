#include "game_quality_service.h"

#include "steam_tag_service.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace arachnel::core {

namespace {

constexpr qint64 kMaxAgeDays = 30;
constexpr int kRequestGapMs = 250;
constexpr int kResultsPerUpdate = 200;
constexpr int kInAppPurchasePenalty = 8;
// Average playtime this many times the median: a small group plays far more than most.
constexpr double kCompulsionSkew = 3.0;

QString cacheFilePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/steam-quality-cache.json");
}

QNetworkRequest jsonRequest(const QUrl& url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Arachnel/0.1"));
    request.setTransferTimeout(30000);
    return request;
}

QString scoreLabel(int score)
{
    if (score >= 85)
        return QStringLiteral("Excellent");
    if (score >= 75)
        return QStringLiteral("Great");
    if (score >= 65)
        return QStringLiteral("Good");
    if (score >= 50)
        return QStringLiteral("Mixed");
    return QStringLiteral("Weak");
}

} // namespace

GameQualityService::GameQualityService(const SteamTagService* store, QObject* parent)
    : QObject(parent)
    , m_store(store)
    , m_network(new QNetworkAccessManager(this))
{
    // {"appid":[fetchedDay, achievementCount, top%, median%, averageMinutes, medianMinutes]}
    QFile file(cacheFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        const QJsonArray row = it.value().toArray();
        if (row.size() < 6)
            continue;
        m_stats.insert(it.key(), Stats{row.at(0).toInteger(), row.at(1).toInt(), row.at(2).toDouble(),
                                       row.at(3).toDouble(), row.at(4).toInt(), row.at(5).toInt()});
    }
}

GameQualityService::Breakdown GameQualityService::breakdown(const QString& appId) const
{
    Breakdown b;
    const SteamTagService::Reviews reviews = m_store ? m_store->reviews(appId) : SteamTagService::Reviews{};
    if (reviews.count <= 0)
        return b;
    const Stats stats = m_stats.value(appId);

    // Weighted average over the parts we have; missing parts drop out of the weights.
    b.rating = SteamTagService::ratingX100(reviews) / 100.0;
    double total = b.rating * 55;
    double weights = 55;

    if (stats.achievementCount >= 3 && stats.topAchievement > 0) {
        // median/top achievement % is ~0.17 for a typical Steam game and ~0.3 for the top quarter:
        // full marks at 0.3, so typical games land mid-scale.
        b.progress = qMin(1.0, stats.medianAchievement / stats.topAchievement / 0.3) * 100;
        total += b.progress * 25;
        weights += 25;
    }

    if (stats.medianMinutes > 0 && stats.averageMinutes >= 0) {
        b.skew = double(stats.averageMinutes) / stats.medianMinutes;
        // 1.5x or less is normal spread; 4x and up means a few players carry the hours.
        b.playtimeHealth = qBound(0.0, (4.0 - b.skew) / 2.5, 1.0) * 100;
        total += b.playtimeHealth * 20;
        weights += 20;
    }

    b.score = qRound(total / weights) - (reviews.inAppPurchases ? kInAppPurchasePenalty : 0);
    b.score = qBound(0, b.score, 100);
    return b;
}

QVariantMap GameQualityService::details(const QString& appId) const
{
    const Breakdown b = breakdown(appId);
    if (b.score < 0)
        return {};
    const SteamTagService::Reviews reviews = m_store->reviews(appId);
    const Stats stats = m_stats.value(appId);
    return {
        {QStringLiteral("score"), b.score},
        {QStringLiteral("label"), scoreLabel(b.score)},
        {QStringLiteral("rating"), qRound(b.rating)},
        {QStringLiteral("reviewCount"), reviews.count},
        {QStringLiteral("percentPositive"), reviews.percentPositive},
        {QStringLiteral("inAppPurchases"), reviews.inAppPurchases},
        {QStringLiteral("achievementsChecked"), stats.fetchedDay > 0},
        {QStringLiteral("achievementCount"), stats.achievementCount},
        {QStringLiteral("topAchievement"), stats.topAchievement},
        {QStringLiteral("medianAchievement"), stats.medianAchievement},
        {QStringLiteral("medianHours"), stats.medianMinutes < 0 ? -1.0 : stats.medianMinutes / 60.0},
        {QStringLiteral("averageHours"), stats.averageMinutes < 0 ? -1.0 : stats.averageMinutes / 60.0},
        {QStringLiteral("compulsion"), b.skew >= kCompulsionSkew},
        {QStringLiteral("earlyDropOff"), b.progress >= 0 && b.progress < 30},
    };
}

QSet<quint32> GameQualityService::appsWithScoreAtLeast(int minScore) const
{
    QSet<quint32> apps;
    for (auto it = m_stats.constBegin(); it != m_stats.constEnd(); ++it) {
        if (breakdown(it.key()).score >= minScore)
            apps.insert(it.key().toUInt());
    }
    return apps;
}

void GameQualityService::fetchNow(const QString& appId)
{
    if (appId.isEmpty())
        return;
    const qint64 staleBefore = QDate::currentDate().toJulianDay() - kMaxAgeDays;
    const Stats stats = m_stats.value(appId);
    // The page re-reads quality on every change; ask each source once per open.
    if (stats.fetchedDay < staleBefore && !m_inFlight.contains(QStringLiteral("a:") + appId)) {
        m_inFlight.insert(QStringLiteral("a:") + appId);
        requestAchievements(appId, true);
    }
    if (stats.medianMinutes < 0 && !m_inFlight.contains(QStringLiteral("s:") + appId)) {
        m_inFlight.insert(QStringLiteral("s:") + appId);
        requestSteamSpy(appId);
    }
}

void GameQualityService::fetchMissing(const QStringList& appIds)
{
    const qint64 staleBefore = QDate::currentDate().toJulianDay() - kMaxAgeDays;
    QSet<QString> queued(m_queue.cbegin(), m_queue.cend());
    for (const QString& id : appIds) {
        if (id.isEmpty() || queued.contains(id) || m_stats.value(id).fetchedDay >= staleBefore)
            continue;
        m_queue.append(id);
        queued.insert(id);
    }
    if (!m_busy)
        sendNext();
}

void GameQualityService::sendNext()
{
    if (m_queue.isEmpty()) {
        m_busy = false;
        if (m_unsaved > 0) {
            m_unsaved = 0;
            save();
            emit dataUpdated();
        }
        return;
    }
    m_busy = true;
    requestAchievements(m_queue.takeFirst(), false);
}

void GameQualityService::requestAchievements(const QString& appId, bool urgent)
{
    QUrl url(QStringLiteral(
        "https://api.steampowered.com/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/"));
    url.setQuery(QStringLiteral("gameid=%1").arg(appId));
    QNetworkReply* reply = m_network->get(jsonRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, appId, urgent]() {
        reply->deleteLater();
        if (urgent)
            m_inFlight.remove(QStringLiteral("a:") + appId);
        // 403/404 = no achievements: still a valid answer (progress just drops out of the score).
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status != 403 && status != 404) {
            if (!urgent) {
                // Offline or throttled: stop (saving what landed); requeued on the next catalog load.
                m_queue.clear();
                sendNext();
            }
            return;
        }
        QList<double> percents;
        const QJsonArray list = QJsonDocument::fromJson(reply->readAll())
                                    .object()
                                    .value(QStringLiteral("achievementpercentages"))
                                    .toObject()
                                    .value(QStringLiteral("achievements"))
                                    .toArray();
        for (const QJsonValue& v : list)
            percents.append(v.toObject().value(QStringLiteral("percent")).toVariant().toDouble());
        std::sort(percents.begin(), percents.end(), std::greater<double>());

        Stats& stats = m_stats[appId];
        stats.fetchedDay = QDate::currentDate().toJulianDay();
        stats.achievementCount = int(percents.size());
        stats.topAchievement = percents.isEmpty() ? -1 : percents.first();
        stats.medianAchievement = percents.isEmpty() ? -1 : percents.at(percents.size() / 2);

        if (urgent) {
            save();
            emit qualityChanged(appId);
            emit dataUpdated();
            return;
        }
        if (++m_unsaved >= kResultsPerUpdate) {
            m_unsaved = 0;
            save();
            emit dataUpdated();
        }
        QTimer::singleShot(kRequestGapMs, this, &GameQualityService::sendNext);
    });
}

void GameQualityService::requestSteamSpy(const QString& appId)
{
    QUrl url(QStringLiteral("https://steamspy.com/api.php"));
    url.setQuery(QStringLiteral("request=appdetails&appid=%1").arg(appId));
    QNetworkReply* reply = m_network->get(jsonRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, appId]() {
        reply->deleteLater();
        m_inFlight.remove(QStringLiteral("s:") + appId);
        // SteamSpy often answers "Too many connections" (not JSON): skip, the panel shows less.
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() != QNetworkReply::NoError || !doc.isObject())
            return;
        const QJsonObject o = doc.object();
        const int median = o.value(QStringLiteral("median_forever")).toInt(-1);
        if (median <= 0)
            return;
        Stats& stats = m_stats[appId];
        stats.medianMinutes = median;
        stats.averageMinutes = o.value(QStringLiteral("average_forever")).toInt(-1);
        save();
        emit qualityChanged(appId);
    });
}

void GameQualityService::save() const
{
    QJsonObject root;
    for (auto it = m_stats.constBegin(); it != m_stats.constEnd(); ++it) {
        const Stats& s = it.value();
        root.insert(it.key(), QJsonArray{s.fetchedDay, s.achievementCount, s.topAchievement,
                                         s.medianAchievement, s.averageMinutes, s.medianMinutes});
    }
    QSaveFile file(cacheFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.commit();
}

} // namespace arachnel::core
