#include "steam_tag_service.h"

#include "catalog_genre_normalize.h"

#include <QDate>
#include <QDateTime>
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

#include <cmath>

namespace arachnel::core {

namespace {

// GetItems answers HTTP 400 past ~250 ids (URL length); 200 leaves headroom.
constexpr int kBatchSize = 200;
// Apply + save every 25 batches (~5000 games) so the catalog fills in while fetching.
constexpr int kBatchesPerUpdate = 25;
// Review counts move; tags barely do. Refetch both after two weeks.
constexpr qint64 kStoreDataMaxAgeDays = 14;
constexpr int kStoreCacheVersion = 3;
constexpr qint64 kPlayersMaxAgeSecs = 3 * 24 * 3600;
// SteamSpy allows one "all" request per minute and often answers "Too many connections".
constexpr int kSteamSpyIntervalMs = 61 * 1000;
constexpr int kSteamSpyRetryMs = 5 * 60 * 1000;
constexpr int kSteamSpyMaxFailures = 6;

QString dataFilePath(const QString& name)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + name;
}

quint64 bitsForTags(const QList<int>& tagIds)
{
    quint64 bits = 0;
    for (int id : tagIds)
        bits |= curatedGenreBit(genreKeyForSteamTagId(id));
    return bits;
}

QNetworkRequest jsonRequest(const QUrl& url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Arachnel/0.1"));
    request.setTransferTimeout(30000);
    return request;
}

} // namespace

SteamTagService::SteamTagService(QObject* parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
{
    // Store cache v3: {"_v":3,"apps":{"appid":[fetchedDay, reviewCount, percent, inAppPurchases, tag...]}}.
    // Older versions lack fields; they are dropped and refetched once.
    QFile file(dataFilePath(QStringLiteral("steam-tags-cache.json")));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        if (root.value(QStringLiteral("_v")).toInt() == kStoreCacheVersion) {
            const QJsonObject apps = root.value(QStringLiteral("apps")).toObject();
            for (auto it = apps.constBegin(); it != apps.constEnd(); ++it) {
                const QJsonArray row = it.value().toArray();
                if (row.size() < 4)
                    continue;
                QList<int> tags;
                for (qsizetype i = 4; i < row.size(); ++i)
                    tags.append(row.at(i).toInt());
                m_fetchedDay.insert(it.key(), row.at(0).toInteger());
                m_reviews.insert(it.key(), Reviews{row.at(1).toInt(),
                                                   quint8(row.at(2).toInt()),
                                                   row.at(3).toInt() != 0});
                m_bits.insert(it.key(), bitsForTags(tags));
                m_tags.insert(it.key(), std::move(tags));
            }
        }
    }

    QFile players(dataFilePath(QStringLiteral("steam-players-cache.json")));
    if (players.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(players.readAll()).object();
        m_playersStartedAt = root.value(QStringLiteral("startedAt")).toInteger();
        m_steamSpyPage = root.value(QStringLiteral("nextPage")).toInt();
        const QJsonObject apps = root.value(QStringLiteral("apps")).toObject();
        for (auto it = apps.constBegin(); it != apps.constEnd(); ++it)
            m_players.insert(it.key(), it.value().toInt());
    }
}

int SteamTagService::ratingX100(const Reviews& reviews)
{
    if (reviews.count <= 0)
        return 0;
    const double positive = reviews.percentPositive / 100.0;
    const double rating = positive - (positive - 0.5) * std::pow(2.0, -std::log10(reviews.count + 1.0));
    return static_cast<int>(qBound(0.0, rating, 1.0) * 10000.0);
}

quint64 SteamTagService::genreBits(const QString& appId) const
{
    return m_bits.value(appId);
}

QSet<quint32> SteamTagService::appsWithTag(int tagId) const
{
    if (m_appsByTagDirty) {
        m_appsByTag.clear();
        for (auto it = m_tags.constBegin(); it != m_tags.constEnd(); ++it) {
            const quint32 appId = it.key().toUInt();
            for (int tag : it.value())
                m_appsByTag[tag].insert(appId);
        }
        m_appsByTagDirty = false;
    }
    return m_appsByTag.value(tagId);
}

void SteamTagService::loadTagNames(const QString& uiLanguage)
{
    const QString lang = uiLanguage.trimmed().toLower() == QLatin1String("ru")
        ? QStringLiteral("russian")
        : QStringLiteral("english");
    if (lang == m_tagNamesLanguage)
        return;
    m_tagNamesLanguage = lang;
    const QString path = dataFilePath(QStringLiteral("steam-tag-names-%1.json").arg(lang));

    const auto apply = [this](const QByteArray& json) {
        QHash<int, QString> names;
        for (const QJsonValue& v : QJsonDocument::fromJson(json).array()) {
            const QJsonObject tag = v.toObject();
            const QString name = tag.value(QStringLiteral("name")).toString().trimmed();
            if (!name.isEmpty())
                names.insert(tag.value(QStringLiteral("tagid")).toInt(), name);
        }
        if (names.isEmpty())
            return false;
        m_tagNames = std::move(names);
        emit tagNamesChanged();
        return true;
    };

    QFile cached(path);
    if (cached.open(QIODevice::ReadOnly))
        apply(cached.readAll());

    QNetworkReply* reply = m_network->get(jsonRequest(
        QUrl(QStringLiteral("https://store.steampowered.com/tagdata/populartags/%1").arg(lang))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, lang, path, apply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError || lang != m_tagNamesLanguage)
            return;
        const QByteArray json = reply->readAll();
        if (!apply(json))
            return;
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(json);
            file.commit();
        }
    });
}

void SteamTagService::fetchMissing(const QStringList& appIds)
{
    const qint64 staleBefore = QDate::currentDate().toJulianDay() - kStoreDataMaxAgeDays;
    QSet<QString> queued(m_queue.cbegin(), m_queue.cend());
    for (const QString& id : appIds) {
        if (id.isEmpty() || queued.contains(id))
            continue;
        if (m_tags.contains(id) && m_fetchedDay.value(id) >= staleBefore)
            continue;
        m_queue.append(id);
        queued.insert(id);
    }
    if (!m_busy)
        sendNextBatch();
}

void SteamTagService::sendNextBatch()
{
    if (m_queue.isEmpty()) {
        finishRun();
        return;
    }
    m_busy = true;
    const QStringList batch = m_queue.mid(0, kBatchSize);
    m_queue.remove(0, batch.size());

    QJsonArray ids;
    for (const QString& id : batch)
        ids.append(QJsonObject{{QStringLiteral("appid"), id.toLongLong()}});
    const QJsonObject input{
        {QStringLiteral("ids"), ids},
        {QStringLiteral("context"), QJsonObject{{QStringLiteral("language"), QStringLiteral("english")},
                                                {QStringLiteral("country_code"), QStringLiteral("US")}}},
        {QStringLiteral("data_request"), QJsonObject{{QStringLiteral("include_tag_count"), 20},
                                                     {QStringLiteral("include_reviews"), true}}},
    };
    QUrl url(QStringLiteral("https://api.steampowered.com/IStoreBrowseService/GetItems/v1/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("input_json"),
                       QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Compact)));
    url.setQuery(query);

    QNetworkReply* reply = m_network->get(jsonRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, batch]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // Offline or throttled: stop here; the rest is queued again on the next catalog load.
            m_queue.clear();
            finishRun();
            return;
        }
        const qint64 today = QDate::currentDate().toJulianDay();
        const QJsonArray items = QJsonDocument::fromJson(reply->readAll())
                                     .object()
                                     .value(QStringLiteral("response"))
                                     .toObject()
                                     .value(QStringLiteral("store_items"))
                                     .toArray();
        for (const QJsonValue& value : items) {
            const QJsonObject item = value.toObject();
            const QString appId = QString::number(item.value(QStringLiteral("appid")).toInteger());
            QList<int> tags;
            for (const QJsonValue& tag : item.value(QStringLiteral("tagids")).toArray())
                tags.append(tag.toInt());
            const QJsonObject summary = item.value(QStringLiteral("reviews"))
                                            .toObject()
                                            .value(QStringLiteral("summary_filtered"))
                                            .toObject();
            const QJsonArray features = item.value(QStringLiteral("categories"))
                                            .toObject()
                                            .value(QStringLiteral("feature_categoryids"))
                                            .toArray();
            m_reviews.insert(appId,
                             Reviews{summary.value(QStringLiteral("review_count")).toInt(),
                                     quint8(summary.value(QStringLiteral("percent_positive")).toInt()),
                                     features.contains(QJsonValue(35))});
            m_bits.insert(appId, bitsForTags(tags));
            m_tags.insert(appId, std::move(tags));
        }
        // Delisted apps come back without data: remember them so they are not asked every start.
        for (const QString& id : batch) {
            if (!m_tags.contains(id))
                m_tags.insert(id, {});
            m_fetchedDay.insert(id, today);
        }
        m_appsByTagDirty = true;
        if (++m_unsavedBatches >= kBatchesPerUpdate) {
            m_unsavedBatches = 0;
            ++m_revision;
            save();
            emit dataUpdated();
        }
        // Small gap between batches to stay polite with the public store API.
        QTimer::singleShot(250, this, &SteamTagService::sendNextBatch);
    });
}

void SteamTagService::finishRun()
{
    m_busy = false;
    if (m_unsavedBatches == 0)
        return;
    m_unsavedBatches = 0;
    ++m_revision;
    save();
    emit dataUpdated();
}

void SteamTagService::save() const
{
    QJsonObject apps;
    for (auto it = m_tags.constBegin(); it != m_tags.constEnd(); ++it) {
        const Reviews r = m_reviews.value(it.key());
        QJsonArray row{m_fetchedDay.value(it.key()), r.count, r.percentPositive, r.inAppPurchases ? 1 : 0};
        for (int id : it.value())
            row.append(id);
        apps.insert(it.key(), row);
    }
    QSaveFile file(dataFilePath(QStringLiteral("steam-tags-cache.json")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("_v"), kStoreCacheVersion},
                                         {QStringLiteral("apps"), apps}})
                   .toJson(QJsonDocument::Compact));
    file.commit();
}

void SteamTagService::fetchPlayers()
{
    if (m_playersBusy)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const bool stale = now - m_playersStartedAt > kPlayersMaxAgeSecs;
    if (!stale && m_steamSpyPage < 0)
        return;
    if (stale) {
        // New pass; old numbers stay until replaced.
        m_playersStartedAt = now;
        m_steamSpyPage = 0;
    }
    m_playersBusy = true;
    m_steamSpyFailures = 0;

    // Steam's own chart first: reliable, and the top of "most played" is what people look at.
    QNetworkReply* reply = m_network->get(jsonRequest(
        QUrl(QStringLiteral("https://api.steampowered.com/ISteamChartsService/GetMostPlayedGames/v1/"))));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonArray ranks = QJsonDocument::fromJson(reply->readAll())
                                         .object()
                                         .value(QStringLiteral("response"))
                                         .toObject()
                                         .value(QStringLiteral("ranks"))
                                         .toArray();
            for (const QJsonValue& v : ranks) {
                const QJsonObject rank = v.toObject();
                const QString appId = QString::number(rank.value(QStringLiteral("appid")).toInteger());
                m_players.insert(appId, rank.value(QStringLiteral("peak_in_game")).toInt());
                m_chartApps.insert(appId);
            }
            if (!ranks.isEmpty()) {
                savePlayers();
                emit dataUpdated();
            }
        }
        fetchSteamSpyPage();
    });
}

void SteamTagService::fetchSteamSpyPage()
{
    if (m_steamSpyPage < 0) {
        m_playersBusy = false;
        return;
    }
    QUrl url(QStringLiteral("https://steamspy.com/api.php"));
    url.setQuery(QStringLiteral("request=all&page=%1").arg(m_steamSpyPage));
    QNetworkReply* reply = m_network->get(jsonRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() != QNetworkReply::NoError || !doc.isObject()) {
            // Past the last page SteamSpy errors too; after a few misses call the pass done.
            if (++m_steamSpyFailures >= kSteamSpyMaxFailures) {
                m_steamSpyPage = -1;
                m_playersBusy = false;
                savePlayers();
                return;
            }
            QTimer::singleShot(kSteamSpyRetryMs, this, &SteamTagService::fetchSteamSpyPage);
            return;
        }
        m_steamSpyFailures = 0;
        const QJsonObject apps = doc.object();
        for (auto it = apps.constBegin(); it != apps.constEnd(); ++it) {
            // Steam's own chart is fresher for the top 100.
            const int ccu = it.value().toObject().value(QStringLiteral("ccu")).toInt(-1);
            if (ccu >= 0 && !m_chartApps.contains(it.key()))
                m_players.insert(it.key(), ccu);
        }
        m_steamSpyPage = apps.isEmpty() ? -1 : m_steamSpyPage + 1;
        savePlayers();
        emit dataUpdated();
        if (m_steamSpyPage < 0) {
            m_playersBusy = false;
            return;
        }
        QTimer::singleShot(kSteamSpyIntervalMs, this, &SteamTagService::fetchSteamSpyPage);
    });
}

void SteamTagService::savePlayers() const
{
    QJsonObject apps;
    for (auto it = m_players.constBegin(); it != m_players.constEnd(); ++it)
        apps.insert(it.key(), it.value());
    QSaveFile file(dataFilePath(QStringLiteral("steam-players-cache.json")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("startedAt"), m_playersStartedAt},
                                         {QStringLiteral("nextPage"), m_steamSpyPage},
                                         {QStringLiteral("apps"), apps}})
                   .toJson(QJsonDocument::Compact));
    file.commit();
}

} // namespace arachnel::core
