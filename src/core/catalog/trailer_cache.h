#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
#include <memory>
#endif

class QNetworkAccessManager;
class QNetworkReply;

namespace arachnel::core {

#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
struct TrailerCacheRemuxState;
#endif

/**
 * Keeps Steam store trailers on disk so the player only ever opens local files.
 *
 * A short clip (mp4 / webm) is saved as one file. A full trailer is an HLS stream: one 720p
 * variant and the audio track are downloaded in parallel next to their playlists, and a local
 * master playlist points at them. Played from the network, FFmpeg opens every variant one by one
 * (seconds before the first frame) and blocks the window when the player is closed mid-load.
 */
class TrailerCache : public QObject
{
    Q_OBJECT

public:
    explicit TrailerCache(QObject* parent = nullptr, QString cacheDirectory = {});
    ~TrailerCache() override;

    /** file: URL when the clip is on disk, otherwise empty. */
    QString localUrlFor(const QString& remoteUrl) const;
    /** Starts the download unless it is cached or already running. */
    void prefetch(const QString& remoteUrl);
    /** Cancels an HLS download and removes its cached copy. */
    void discard(const QString& remoteUrl);

    static bool isHls(const QString& url);

signals:
    void ready(const QString& remoteUrl, const QString& localUrl);
    /** 0..1 while an HLS trailer downloads. */
    void progress(const QString& remoteUrl, double fraction);
    void failed(const QString& remoteUrl);

private:
    struct HlsJob {
        QString remoteUrl;
        quint64 generation = 0;
        QSet<QString> waiters;
        QList<QPointer<QNetworkReply>> replies;
        QUrl masterUrl;
        QString dir;
        QString variantInf;
        QString variantUri;
        QString audioUri;
        QStringList files;      // paths relative to the master playlist
        int next = 0;
        int done = 0;
        int running = 0;
        int playlistsPending = 0;
        qint64 bytes = 0;
        bool failed = false;
#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
        std::shared_ptr<TrailerCacheRemuxState> remux;
        bool remuxRunning = false;
#endif
    };

    QString cacheDir() const;
    QString filePathFor(const QString& remoteUrl) const;
    QString hlsDirFor(const QString& remoteUrl) const;
    bool trimToBudget(qint64 reserve = 0);
    void handleFinished(QNetworkReply* reply);

    QNetworkReply* get(const QUrl& url);
    void startHls(const QString& remoteUrl);
    void handleHlsMaster(QNetworkReply* reply);
    void handleHlsPlaylist(QNetworkReply* reply, const QString& localName, const QString& relUri);
    void pumpHls(const QString& remoteUrl);
    void handleHlsFile(QNetworkReply* reply, const QString& relPath);
    void finishHls(const QString& remoteUrl);
    void completeHls(const QString& remoteUrl, const QString& path);
    void failHls(const QString& remoteUrl);

#ifdef ARACHNEL_ENABLE_TRAILER_REMUX
    bool startRemux(const QString& remoteUrl);
#endif

    QString m_cacheDirectory;
    QNetworkAccessManager* m_network = nullptr;
    QSet<QString> m_inFlight;
    QHash<QString, HlsJob> m_hls;
    quint64 m_nextHlsGeneration = 0;
};

} // namespace arachnel::core
