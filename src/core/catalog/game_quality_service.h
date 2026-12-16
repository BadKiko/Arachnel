#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

class QNetworkAccessManager;

namespace arachnel::core {

class SteamTagService;

/**
 * A quality score that tries to separate "good" from "addictive", from public Steam data:
 * player rating (reviews), how far players get (global achievement %), playtime skew
 * (SteamSpy average vs median) and in-app purchases. Achievements are fetched in the
 * background for well-reviewed games; SteamSpy only when a game page opens.
 */
class GameQualityService : public QObject
{
    Q_OBJECT

public:
    /** Score of the "Quality pick" filter tag. */
    static constexpr int kQualityPickScore = 80;

    explicit GameQualityService(const SteamTagService* store, QObject* parent = nullptr);

    /** Every stat behind the score, for the game page. Empty when unknown. */
    QVariantMap details(const QString& appId) const;

    /** Apps whose achievements were checked and that score at least minScore. */
    QSet<quint32> appsWithScoreAtLeast(int minScore) const;

    /** Game page opened: fetch achievements and SteamSpy playtime now. */
    void fetchNow(const QString& appId);

    /** Background: achievements for these apps when missing or older than 30 days. */
    void fetchMissing(const QStringList& appIds);

signals:
    void qualityChanged(const QString& appId);
    /** A batch of background results landed (apply to filters). */
    void dataUpdated();

private:
    struct Stats {
        qint64 fetchedDay = 0;
        int achievementCount = 0;
        double topAchievement = -1; // % of owners with the most common achievement
        double medianAchievement = -1;
        int averageMinutes = -1; // SteamSpy lifetime playtime
        int medianMinutes = -1;
    };

    struct Breakdown {
        int score = -1; // -1 = no Steam reviews
        double rating = 0;
        double progress = -1;
        double playtimeHealth = -1;
        double skew = -1;
    };

    Breakdown breakdown(const QString& appId) const;
    void requestAchievements(const QString& appId, bool urgent);
    void requestSteamSpy(const QString& appId);
    void sendNext();
    void save() const;

    const SteamTagService* m_store = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QHash<QString, Stats> m_stats;
    QStringList m_queue;
    QSet<QString> m_inFlight; // page-open requests, "a:<id>" / "s:<id>"
    bool m_busy = false;
    int m_unsaved = 0;
};

} // namespace arachnel::core
