#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QFile>
#include <QStandardPaths>
#include <memory>
#include "job_orchestrator.h"
#include "http_download_session.h"
#include "torrent_session.h"
#include "library_store.h"
#include "install_analysis.h"
#define private public
#include "install_session_service.h"
#undef private
#include "install_analyzer.h"
#include "plugin_host.h"
#include "proton_manager.h"

using namespace arachnel::core;
namespace arachnel::core { extern QStringList installedAddonIds; }

class Loopback : public QTcpServer {
public:
    int requests = 0;
    bool failFirst = false;
    Loopback() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (!socket->canReadLine() || socket->property("served").toBool()) return;
                    socket->setProperty("served", true);
                    socket->readAll();
                    ++requests;
                    const QByteArray body = "synthetic payload";
                    if (failFirst && requests == 1)
                        socket->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    else
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size())
                                      + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
    }
    QString url() const { return QString("http://127.0.0.1:%1/setup.exe").arg(serverPort()); }
};

struct Fixture {
    SettingsStore settings;
    JobStore store;
    JobModel model;
    TorrentSession torrent;
    HttpDownloadSession http;
    JobOrchestrator orchestrator;
    LibraryStore library;
    PluginHost plugin;
    InstallAnalyzer analyzer;
    ProtonManager proton;
    InstallSessionService::Hooks hooks;
    std::unique_ptr<InstallSessionService> service;
    CatalogEntry& entry;
    bool& protonReady;
    int checks = 0;

    Fixture(CatalogEntry& e, bool& ready, const QString& root, bool reload = false)
        : orchestrator(&settings, &store, &torrent, &http, &model), entry(e), protonReady(ready) {
        settings.root = root;
        if (reload) { store.load(); orchestrator.restoreJobs(); }
        hooks.fillProtonInstallFields = [](const QString&, const QString&, QString*, QString*, QString*) {};
        hooks.ensureProtonReady = [this] { ++checks; return protonReady; };
        hooks.showNotice = [](const QString&, bool) {};
        hooks.syncCatalogInstallKind = [](const QString&, InstallKind) {};
        hooks.findCatalogEntry = [this](const QString&) { return &entry; };
        hooks.findCatalogAddon = [this](const CatalogEntry&, const QString& id) -> const CatalogComponent* {
            for (const auto& addon : entry.addons) if (addon.id == id) return &addon;
            return nullptr;
        };
        hooks.isAddonInstalled = [](const QString&, const QString&) { return false; };
        hooks.addonArtifactPath = [](const QString&, const QString&) { return QStringLiteral("stale-cache"); };
        hooks.markAddonInstalled = [](const QString&, const QString&, const QString&) {};
        hooks.reconcileJobInstallState = [] {};
        service = std::make_unique<InstallSessionService>(&settings, &library, &store, &model,
                      &orchestrator, &plugin, &analyzer, &proton, nullptr, hooks);
        QObject::connect(&orchestrator, &JobOrchestrator::downloadCompleted, &orchestrator,
            [this](const QString& id, const QString&, const QString& source, const QString& path,
                   JobKind kind, const QString& lib) {
                service->startPluginInstall(entry, source, path, kind, lib, id);
            });
    }
    void finish() {
        InstallResult result; result.success = true; result.installPath = settings.root + "/installed";
        plugin.finish(result);
    }
};

static CatalogEntry makeEntry(const Loopback& server) {
    CatalogEntry entry; entry.id = "synthetic"; entry.title = "Synthetic"; entry.sourceId = "source";
    entry.magnetUris = {server.url()};
    for (const QString id : {QStringLiteral("chosen"), QStringLiteral("unselected")}) {
        CatalogComponent addon; addon.id = id; addon.downloadUrl = server.url(); entry.addons.append(addon);
    }
    return entry;
}

class ProtonRetryTest : public QObject {
    Q_OBJECT
private slots:
    void selection_data() {
        QTest::addColumn<bool>("restart");
        QTest::addColumn<QStringList>("selected");
        QTest::newRow("same-empty") << false << QStringList{};
        QTest::newRow("same-selected") << false << QStringList{"chosen"};
        QTest::newRow("reload-empty") << true << QStringList{};
        QTest::newRow("reload-selected") << true << QStringList{"chosen"};
    }
    void selection() {
        QFETCH(bool, restart); QFETCH(QStringList, selected);
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; installedAddonIds.clear();
        auto f = std::make_unique<Fixture>(entry, ready, tmp.path());
        const QString id = f->orchestrator.startCatalogDownload(entry, JobKind::Install);
        QVERIFY(!id.isEmpty()); f->service->beginInstallSession(entry.id, id, entry.sourceId, selected);
        QTRY_VERIFY_WITH_TIMEOUT(f->store.jobById(id) && f->store.jobById(id)->status == "failed", 5000);
        QCOMPARE(server.requests, 1); QVERIFY(!f->service->m_installSessions.contains(entry.id));
        f->orchestrator.retryJob(id);
        QTRY_COMPARE_WITH_TIMEOUT(f->checks, 2, 5000);
        QCOMPARE(server.requests, 1); QCOMPARE(f->plugin.calls, 0);
        QVERIFY(!f->service->m_installSessions.contains(entry.id));
        if (restart) { f->store.save(); f.reset(); f = std::make_unique<Fixture>(entry, ready, tmp.path(), true); }
        QVERIFY(f->store.jobById(id));
        ready = true; f->orchestrator.retryJob(id);
        QTRY_COMPARE_WITH_TIMEOUT(f->plugin.calls, 1, 5000);
        QCOMPARE(f->plugin.path, f->store.jobById(id)->artifactPath);
        QVERIFY(f->plugin.finish); f->finish();
        QCOMPARE(installedAddonIds, selected);
        QCOMPARE(server.requests, 1);
    }
    void tamperedOrMissingSelection_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("missing") << QStringLiteral("missing");
        QTest::newRow("wrong-job") << QStringLiteral("job");
        QTest::newRow("wrong-entry") << QStringLiteral("entry");
        QTest::newRow("wrong-source") << QStringLiteral("source");
    }
    void tamperedOrMissingSelection() {
        QFETCH(QString, change);
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; installedAddonIds.clear();
        auto f = std::make_unique<Fixture>(entry, ready, tmp.path());
        const QString id = f->orchestrator.startCatalogDownload(entry, JobKind::Install);
        f->service->beginInstallSession(entry.id, id, entry.sourceId, {"chosen"});
        QTRY_VERIFY_WITH_TIMEOUT(f->store.jobById(id) && f->store.jobById(id)->status == "failed", 5000);
        JobEntry job = *f->store.jobById(id);
        if (change == "missing") job.hasInstallSelection = false;
        if (change == "job") job.installSelectionJobId = "old-job";
        if (change == "entry") job.installSelectionEntryId = "other-entry";
        if (change == "source") job.installSelectionSourceId = "other-source";
        f->store.upsertJob(job); f->store.save(); f.reset();
        f = std::make_unique<Fixture>(entry, ready, tmp.path(), true); ready = true;
        f->orchestrator.retryJob(id); QTRY_COMPARE_WITH_TIMEOUT(f->plugin.calls, 1, 5000);
        f->finish(); QVERIFY(installedAddonIds.isEmpty()); QCOMPARE(server.requests, 1);
    }
    void invalidArtifact_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("same-size-tamper") << QStringLiteral("tamper");
        QTest::newRow("outside-job") << QStringLiteral("outside");
    }
    void invalidArtifact() {
        QFETCH(QString, change);
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; Fixture f(entry, ready, tmp.path());
        const QString id = f.orchestrator.startCatalogDownload(entry, JobKind::Install);
        f.service->beginInstallSession(entry.id, id, entry.sourceId, {});
        QTRY_VERIFY_WITH_TIMEOUT(f.store.jobById(id) && f.store.jobById(id)->status == "failed", 5000);
        JobEntry job = *f.store.jobById(id);
        if (change == "tamper") {
            QFile file(job.artifactPath); QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(QByteArray(job.httpArtifactSize, 'x')), job.httpArtifactSize); file.close();
        } else {
            QFile file(tmp.filePath("outside.exe")); QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("synthetic payload"); file.close(); job.artifactPath = file.fileName();
            f.store.upsertJob(job); f.model.updateJob(job);
        }
        ready = true; f.orchestrator.retryJob(id);
        QTRY_VERIFY_WITH_TIMEOUT(f.store.jobById(id)->installRetryReason.isEmpty(), 5000);
        QCOMPARE(f.plugin.calls, 0); QCOMPARE(server.requests, 1);
    }
    void removedAndForeign() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; Fixture f(entry, ready, tmp.path());
        const QString id = f.orchestrator.startCatalogDownload(entry, JobKind::Install);
        f.service->beginInstallSession(entry.id, id, entry.sourceId, {});
        QTRY_VERIFY_WITH_TIMEOUT(f.store.jobById(id) && f.store.jobById(id)->status == "failed", 5000);
        f.service->startPluginInstall(entry, "other-source", f.store.jobById(id)->artifactPath, JobKind::Install, {}, id);
        QCOMPARE(f.plugin.calls, 0); QCOMPARE(f.checks, 1);
        ready = true; f.orchestrator.retryJob(id); f.orchestrator.removeJob(id);
        QTest::qWait(300); QVERIFY(!f.store.jobById(id)); QCOMPARE(f.plugin.calls, 0);
    }
    void staleCallback() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; Fixture f(entry, ready, tmp.path());
        const QString id = f.orchestrator.startCatalogDownload(entry, JobKind::Install);
        f.service->beginInstallSession(entry.id, id, entry.sourceId, {});
        QTRY_VERIFY_WITH_TIMEOUT(f.store.jobById(id) && f.store.jobById(id)->status == "failed", 5000);
        ready = true; f.orchestrator.retryJob(id); QTRY_COMPARE_WITH_TIMEOUT(f.plugin.calls, 1, 5000);
        auto oldFinish = f.plugin.finish;
        f.orchestrator.cancelJob(id);
        f.service->cancelEntry(entry.id);
        const QString newer = f.orchestrator.startPluginOwnedDownload(entry, JobKind::Install);
        QVERIFY(!newer.isEmpty()); QVERIFY(newer != id);
        f.service->beginInstallSession(entry.id, newer, entry.sourceId, {"chosen"});
        f.service->startPluginInstall(entry, entry.sourceId, tmp.path(), JobKind::Install, {}, newer);
        QCOMPARE(f.plugin.calls, 2);
        QVERIFY(f.service->m_installSessions.contains(entry.id));
        InstallResult result; result.success = true; oldFinish(result);
        QCOMPARE(f.service->m_installSessions.value(entry.id).gameJobId, newer);
        QCOMPARE(f.service->m_installSessions.value(entry.id).selectedAddonIds, QStringList({"chosen"}));
        QVERIFY(f.service->m_installingEntries.contains(entry.id));
    }
    void networkRetry() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid()); Loopback server; server.failFirst = true; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server); bool ready = false; Fixture f(entry, ready, tmp.path());
        const QString id = f.orchestrator.startCatalogDownload(entry, JobKind::Install);
        QTRY_VERIFY_WITH_TIMEOUT(f.store.jobById(id) && f.store.jobById(id)->status == "failed", 5000);
        QCOMPARE(server.requests, 1); f.orchestrator.retryJob(id);
        QTRY_COMPARE_WITH_TIMEOUT(server.requests, 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(f.checks, 1, 5000); QCOMPARE(f.plugin.calls, 0);
        // Jobs persisted by older versions have no structured reason or hash.
        JobEntry legacy = *f.store.jobById(id);
        legacy.installRetryReason.clear();
        legacy.httpArtifactSha256.clear();
        legacy.httpArtifactSize = -1;
        f.store.upsertJob(legacy);
        f.model.updateJob(legacy);
        f.orchestrator.retryJob(id);
        QTRY_COMPARE_WITH_TIMEOUT(server.requests, 3, 5000);
    }
    void doubleClickAfterFastHttpCompletionReusesJob() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Loopback server; QVERIFY(server.listen(QHostAddress::LocalHost));
        auto entry = makeEntry(server);
        SettingsStore settings; settings.root = tmp.path();
        JobStore store; JobModel jobs; TorrentSession torrent; HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        const QString firstId = orchestrator.startCatalogDownload(entry, JobKind::Download);
        QVERIFY(!firstId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(store.jobById(firstId) && store.jobById(firstId)->status == "completed", 5000);
        bool reused = false;
        const QString secondId =
            orchestrator.startCatalogDownload(entry, JobKind::Download, {}, &reused);
        QCOMPARE(secondId, firstId);
        QVERIFY(reused);
        QCOMPARE(jobs.rowCount(), 1);
        QCOMPARE(server.requests, 1);
    }
};

int main(int argc, char** argv) {
    QTemporaryDir profile;
    if (!profile.isValid()) return 1;
    qputenv("APPDATA", profile.path().toUtf8());
    qputenv("LOCALAPPDATA", profile.path().toUtf8());
    qputenv("XDG_DATA_HOME", profile.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", profile.path().toUtf8());
    qputenv("XDG_CACHE_HOME", profile.path().toUtf8());
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("ArachnelDl3Test");
    QCoreApplication::setApplicationName("proton-retry");
    ProtonRetryTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_proton_retry.moc"
