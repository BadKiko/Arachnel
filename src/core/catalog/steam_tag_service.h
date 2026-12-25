#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QStringList>

class QNetworkAccessManager;

namespace arachnel::core {

/**
 * Steam store data for the whole catalog, fetched in the background and cached on disk:
 * - user tags (Metroidvania, City Builder...) and review stats, batched from the store API;
 * - players: Steam's live top 100 plus SteamSpy's daily peak for the rest (best effort).
 * Catalog sources only carry Steam's ~20 coarse genres and no popularity data.
 */
class SteamTagService : public QObject
{
    Q_OBJECT

public:
    struct Reviews {
        int count = 0;
        quint8 percentPositive = 0;
        bool inAppPurchases = false; // store feature category 35
    };

    /**
     * SteamDB rating x100 (0-10000): pulls % positive toward 50% when there are few reviews,
     * so 97% of a million beats 99% of a hundred. 0 without reviews.
     */
    static int ratingX100(const Reviews& reviews);

    explicit SteamTagService(QObject* parent = nullptr);

    /** Curated genre bits from the cached tags of a Steam app, 0 when unknown. */
    quint64 genreBits(const QString& appId) const;

    /** Cached Steam tag ids of an app (store order, most voted first). */
    QList<int> tagIds(const QString& appId) const { return m_tags.value(appId); }

    Reviews reviews(const QString& appId) const { return m_reviews.value(appId); }

    /** Daily peak players (live top 100 first, then SteamSpy), -1 when unknown. */
    int peakPlayers(const QString& appId) const { return m_players.value(appId, -1); }

    /** Numeric app ids that carry a Steam tag. */
    QSet<quint32> appsWithTag(int tagId) const;

    /** Localized Steam tag name, empty until the tag list arrives. */
    QString tagName(int tagId) const { return m_tagNames.value(tagId); }

    /** Load Steam's tag names for a UI language (cached, then refreshed from the store). */
    void loadTagNames(const QString& uiLanguage);

    /** Queue every app id with no store data yet, or data older than two weeks. */
    void fetchMissing(const QStringList& appIds);

    /** Bumped whenever new tags/reviews arrive (player updates do not bump it). */
    int revision() const { return m_revision; }

    /** Refresh player counts when the cached ones are older than three days. */
    void fetchPlayers();

signals:
    void tagNamesChanged();
    /** New tags, reviews or player counts are ready to apply. */
    void dataUpdated();

private:
    void sendNextBatch();
    void finishRun();
    void save() const;
    void fetchSteamSpyPage();
    void savePlayers() const;

    QNetworkAccessManager* m_network = nullptr;
    QHash<QString, QList<int>> m_tags; // appId -> tag ids; empty = fetched, no tags
    QHash<QString, quint64> m_bits;
    QHash<QString, Reviews> m_reviews;
    QHash<QString, qint64> m_fetchedDay; // Julian day of the last store fetch
    QHash<int, QString> m_tagNames;
    QString m_tagNamesLanguage;
    mutable QHash<int, QSet<quint32>> m_appsByTag; // built lazily from m_tags
    mutable bool m_appsByTagDirty = true;
    QStringList m_queue;
    bool m_busy = false;
    int m_unsavedBatches = 0;
    int m_revision = 1; // cached data counts as the first revision

    QHash<QString, int> m_players;
    QSet<QString> m_chartApps; // in Steam's top-100 chart this session
    qint64 m_playersStartedAt = 0; // unix secs the current player pass began
    int m_steamSpyPage = 0; // next page to fetch; -1 = pass complete
    int m_steamSpyFailures = 0;
    bool m_playersBusy = false;
};

} // namespace arachnel::core
