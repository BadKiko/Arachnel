#pragma once

#include <QObject>
#include <QString>

class QNetworkReply;

namespace arachnel::core {

class HttpDownloadSession : public QObject
{
    Q_OBJECT

public:
    explicit HttpDownloadSession(QObject* parent = nullptr);
    ~HttpDownloadSession() override;

    bool addJob(const QString& jobId, const QString& url, const QString& referer,
                const QString& saveDirectory);
    void cancel(const QString& jobId);
    void shutdown();

signals:
    void httpProgress(const QString& jobId, int progress, qint64 downloaded, qint64 total);
    void httpFinished(const QString& jobId, const QString& filePath,
                      const QByteArray& sha256, qint64 size);
    void httpFailed(const QString& jobId, const QString& error);

private:
    void scheduleDrain(const QString& jobId, QNetworkReply* reply);
    void drain(const QString& jobId, QNetworkReply* reply);

    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace arachnel::core
