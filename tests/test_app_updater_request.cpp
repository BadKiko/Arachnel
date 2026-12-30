#include "app_updater.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkRequest>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QtTest>

using namespace arachnel::core;

namespace {

QMutex g_warningMutex;
QStringList g_warnings;
QtMessageHandler g_previousHandler = nullptr;

void captureWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    if (type == QtWarningMsg || type == QtCriticalMsg) {
        QMutexLocker locker(&g_warningMutex);
        g_warnings.append(message);
    }
    if (g_previousHandler)
        g_previousHandler(type, context, message);
}

} // namespace

class AppUpdaterRequestTest : public QObject
{
    Q_OBJECT

private slots:
    void releaseRequestDisablesKeepAliveAndHttp2();
    void checkForUpdatesClosesConnectionWithoutWarnings();
};

void AppUpdaterRequestTest::releaseRequestDisablesKeepAliveAndHttp2()
{
    const QNetworkRequest request = AppUpdater::buildReleaseRequest(
        QUrl(QStringLiteral("https://api.github.com/repos/BadKiko/Arachnel/releases/latest")));
    QVERIFY(request.attribute(QNetworkRequest::Http2AllowedAttribute).isValid());
    QCOMPARE(request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool(), false);
    QCOMPARE(request.rawHeader("Connection"), QByteArray("close"));
    QCOMPARE(request.transferTimeout(), 15000);
    QCOMPARE(request.rawHeader("Accept"), QByteArray("application/vnd.github+json"));
}

void AppUpdaterRequestTest::checkForUpdatesClosesConnectionWithoutWarnings()
{
    const QString previousVersion = QCoreApplication::applicationVersion();
    QCoreApplication::setApplicationVersion(QStringLiteral("0.2.1-qa.test"));
    const auto restoreVersion = qScopeGuard([&previousVersion]() {
        QCoreApplication::setApplicationVersion(previousVersion);
    });

    {
        QMutexLocker locker(&g_warningMutex);
        g_warnings.clear();
    }
    g_previousHandler = qInstallMessageHandler(captureWarnings);
    const auto restoreHandler = qScopeGuard([]() {
        qInstallMessageHandler(g_previousHandler);
        g_previousHandler = nullptr;
    });

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    QByteArray requestData;
    bool responded = false;
    bool disconnected = false;

    connect(&server, &QTcpServer::newConnection, &server,
            [&server, &requestData, &responded, &disconnected]() {
                while (QTcpSocket* socket = server.nextPendingConnection()) {
                    connect(socket, &QTcpSocket::disconnected, &server,
                            [&disconnected]() { disconnected = true; });
                    connect(socket, &QTcpSocket::readyRead, &server,
                            [socket, &requestData, &responded]() {
                                requestData.append(socket->readAll());
                                if (responded || !requestData.contains("\r\n\r\n"))
                                    return;
                                responded = true;
                                const QByteArray body =
                                    "{\"tag_name\":\"v9.9.9\","
                                    "\"html_url\":\"https://example.test/r\","
                                    "\"assets\":["
                                    "{\"name\":\"Arachnel-9.9.9-Setup.exe\","
                                    "\"browser_download_url\":\"https://example.test/Arachnel-9.9.9-Setup.exe\"},"
                                    "{\"name\":\"Arachnel-9.9.9.AppImage\","
                                    "\"browser_download_url\":\"https://example.test/Arachnel-9.9.9.AppImage\"}"
                                    "]}";
                                const QByteArray response =
                                    "HTTP/1.1 200 OK\r\n"
                                    "Content-Type: application/json\r\n"
                                    "Content-Length: "
                                    + QByteArray::number(body.size())
                                    + "\r\n"
                                      "Connection: close\r\n"
                                      "\r\n"
                                    + body;
                                socket->write(response);
                                socket->flush();
                            });
                }
            });

    AppUpdater updater;
    updater.setApiUrlOverride(
        QUrl(QStringLiteral("http://127.0.0.1:%1/releases/latest").arg(server.serverPort())));

    QSignalSpy finishedSpy(&updater, &AppUpdater::updateCheckFinished);
    updater.checkForUpdates(false);

    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 5000);
    const QList<QVariant> args = finishedSpy.takeFirst();
    QCOMPARE(args.at(0).toBool(), true);
    QCOMPARE(args.at(1).toString(), QStringLiteral("9.9.9"));
    QVERIFY2(requestData.toLower().contains("connection: close"), requestData.constData());
    QTRY_VERIFY_WITH_TIMEOUT(disconnected, 5000);

    QStringList warnings;
    {
        QMutexLocker locker(&g_warningMutex);
        warnings = g_warnings;
    }
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
}

QTEST_GUILESS_MAIN(AppUpdaterRequestTest)
#include "test_app_updater_request.moc"
