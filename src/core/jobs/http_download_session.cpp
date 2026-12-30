#include "http_download_session.h"
#include "http_stream_write.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <QVariant>

#include <memory>

namespace arachnel::core {

struct HttpDownloadSession::Impl {
    struct Transfer {
        QNetworkReply* reply = nullptr;
        QString directory;
        QString filePath;
        std::unique_ptr<QSaveFile> file;
        QCryptographicHash hash{QCryptographicHash::Sha256};
        qint64 size = 0;
        bool finished = false;
        bool scheduled = false;
    };

    QNetworkAccessManager network;
    QHash<QString, std::shared_ptr<Transfer>> transfers;
};

namespace {

constexpr qint64 kChunkSize = 64 * 1024;
constexpr qint64 kDrainBudget = 256 * 1024;

QString filenameFromContentDisposition(const QString& header)
{
    const QRegularExpression re(QStringLiteral(R"(filename\*?=(?:UTF-8''|")?([^";]+))"),
                                QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(header);
    return match.hasMatch() ? QUrl::fromPercentEncoding(match.captured(1).toUtf8()) : QString();
}

QString finalFileName(QNetworkReply* reply)
{
    QString name = filenameFromContentDisposition(
        reply->header(QNetworkRequest::ContentDispositionHeader).toString());
    if (name.isEmpty())
        name = QFileInfo(reply->url().path()).fileName();
    name.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*])")), QStringLiteral("_"));
    name = name.trimmed();
    return name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")
               ? QStringLiteral("download.bin") : name;
}

void cleanupEmptyDir(const QString& dir)
{
    if (!dir.isEmpty())
        QDir().rmdir(dir);
}

} // namespace

HttpDownloadSession::HttpDownloadSession(QObject* parent)
    : QObject(parent)
    , m_impl(new Impl)
{
}

HttpDownloadSession::~HttpDownloadSession()
{
    shutdown();
}

#ifdef ARACHNEL_HTTP_STREAM_TEST
qint64 HttpDownloadSession::testStagedBytes(const QString& jobId) const
{
    if (!m_impl)
        return -1;
    const auto transfer = m_impl->transfers.value(jobId);
    return transfer ? transfer->size : -1;
}
#endif

void HttpDownloadSession::shutdown()
{
    if (!m_impl)
        return;
    const auto transfers = m_impl->transfers;
    m_impl->transfers.clear();
    for (const auto& transfer : transfers) {
        if (transfer->file) {
            transfer->file->cancelWriting();
            transfer->file.reset();
        }
        transfer->reply->disconnect(this);
        transfer->reply->abort();
        delete transfer->reply;
    }
    delete m_impl;
    m_impl = nullptr;
}

bool HttpDownloadSession::addJob(const QString& jobId, const QString& url, const QString& referer,
                                 const QString& saveDirectory)
{
    if (!m_impl || jobId.isEmpty() || url.isEmpty() || saveDirectory.isEmpty()
        || m_impl->transfers.contains(jobId) || !QDir().mkpath(saveDirectory))
        return false;

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) Arachnel/0.1"));
    if (!referer.isEmpty())
        request.setRawHeader("Referer", referer.toUtf8());

    QNetworkReply* reply = m_impl->network.get(request);
    reply->setReadBufferSize(kDrainBudget);
    auto transfer = std::make_shared<Impl::Transfer>();
    transfer->reply = reply;
    transfer->directory = saveDirectory;
    m_impl->transfers.insert(jobId, transfer);

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, jobId, reply](qint64 received, qint64 total) {
                if (!m_impl)
                    return;
                const auto current = m_impl->transfers.value(jobId);
                if (!current || current->reply != reply)
                    return;
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (status >= 400 || reply->error() != QNetworkReply::NoError)
                    return;
                const int progress = total > 0 ? static_cast<int>((received * 100) / total) : 0;
                emit httpProgress(jobId, progress, received, total);
            });
    connect(reply, &QNetworkReply::redirected, this, [this, jobId, reply](const QUrl&) {
        if (!m_impl)
            return;
        const auto current = m_impl->transfers.value(jobId);
        if (!current || current->reply != reply)
            return;
        // Intermediate response bodies are never part of the final payload.
        current->file.reset();
        current->filePath.clear();
        current->hash.reset();
        current->size = 0;
    });
    connect(reply, &QNetworkReply::readyRead, this,
            [this, jobId, reply] { scheduleDrain(jobId, reply); });
    connect(reply, &QNetworkReply::finished, this, [this, jobId, reply] {
        if (!m_impl)
            return;
        const auto current = m_impl->transfers.value(jobId);
        if (!current || current->reply != reply)
            return;
        current->finished = true;
        scheduleDrain(jobId, reply);
    });
    return true;
}

void HttpDownloadSession::scheduleDrain(const QString& jobId, QNetworkReply* reply)
{
    if (!m_impl)
        return;
    const auto transfer = m_impl->transfers.value(jobId);
    if (!transfer || transfer->reply != reply || transfer->scheduled)
        return;
    transfer->scheduled = true;
    QTimer::singleShot(0, this, [this, jobId, guard = QPointer<QNetworkReply>(reply)] {
        if (guard)
            drain(jobId, guard);
    });
}

void HttpDownloadSession::drain(const QString& jobId, QNetworkReply* reply)
{
    if (!m_impl)
        return;
    const auto transfer = m_impl->transfers.value(jobId);
    if (!transfer || transfer->reply != reply)
        return;
    transfer->scheduled = false;

    const auto fail = [this, &jobId, reply, transfer](const QString& error) {
        if (transfer->file) {
            transfer->file->cancelWriting();
            transfer->file.reset();
        }
        const QString dir = transfer->directory;
        m_impl->transfers.remove(jobId);
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        cleanupEmptyDir(dir);
        emit httpFailed(jobId, error);
    };
    const QString saveError = QCoreApplication::translate("Core", "Failed to save file");
    if (transfer->finished && reply->error() != QNetworkReply::NoError) {
        fail(reply->errorString());
        return;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400) {
        if (reply->bytesAvailable() > 0)
            reply->readAll();
        if (transfer->finished)
            fail(reply->errorString().isEmpty()
                     ? QStringLiteral("HTTP %1").arg(status)
                     : reply->errorString());
        return;
    }

    const auto openFile = [&]() {
        if (transfer->file)
            return true;
        transfer->filePath = QDir(transfer->directory).absoluteFilePath(finalFileName(reply));
        transfer->file = std::make_unique<QSaveFile>(transfer->filePath);
        transfer->file->setDirectWriteFallback(false);
        return transfer->file->open(QIODevice::WriteOnly);
    };

    qint64 drained = 0;
    while (reply->bytesAvailable() > 0 && drained < kDrainBudget) {
        const QByteArray chunk = reply->read(qMin(kChunkSize, kDrainBudget - drained));
        if (chunk.isEmpty()) {
            fail(saveError);
            return;
        }
        drained += chunk.size();
        if (reply->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid())
            continue;
        if (!openFile()) {
            fail(saveError);
            return;
        }
        if (!writeHttpChunk(*transfer->file, chunk)) {
            fail(saveError);
            return;
        }
        transfer->hash.addData(chunk);
        transfer->size += chunk.size();
    }

    if (reply->bytesAvailable() > 0) {
        scheduleDrain(jobId, reply);
        return;
    }
    if (!transfer->finished)
        return;
    const QVariant contentLengthVar = reply->header(QNetworkRequest::ContentLengthHeader);
    const qint64 expectedSize = contentLengthVar.isValid() ? contentLengthVar.toLongLong() : -1;
    const bool encoded = !reply->rawHeader("Content-Encoding").trimmed().isEmpty();
    if (!encoded && expectedSize > 0 && transfer->size != expectedSize) {
        fail(QCoreApplication::translate("Core", "Connection closed"));
        return;
    }
    if (!openFile() || !transfer->file->commit()) {
        fail(saveError);
        return;
    }

    const QString filePath = transfer->filePath;
    const QByteArray digest = transfer->hash.result();
    const qint64 size = transfer->size;
    m_impl->transfers.remove(jobId);
    reply->deleteLater();
    emit httpFinished(jobId, filePath, digest, size);
}

void HttpDownloadSession::cancel(const QString& jobId)
{
    if (!m_impl)
        return;
    const auto transfer = m_impl->transfers.take(jobId);
    if (!transfer)
        return;
    if (transfer->file) {
        transfer->file->cancelWriting();
        transfer->file.reset();
    }
    transfer->reply->disconnect(this);
    transfer->reply->abort();
    transfer->reply->deleteLater();
    cleanupEmptyDir(transfer->directory);
}

} // namespace arachnel::core
