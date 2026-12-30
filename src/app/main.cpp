#include <QElapsedTimer>
#include <QCoreApplication>
#include <QDir>
#include <QIcon>
#include <QPixmapCache>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QStyleHints>
#include <QThreadPool>
#include <QWindow>
#include <QString>
#include <QTimer>
#include <cstdio>
#if defined(Q_OS_WIN)
#include <windows.h>
#endif

#if !defined(Q_OS_WIN)
#include <QApplication>
#else
#include <QGuiApplication>
#endif

#include "core/facade/core_controller.h"
#include "core/settings/settings_store.h"
#include "core/i18n/translation_service.h"
#include "crash_log.h"
#include "deep_link.h"
#include "settings_identity.h"
#include "snap_layouts_filter.h"
#include "xcb_fallback.h"

#ifndef QT_QML_MATERIAL_IMPORT_PATH
#define QT_QML_MATERIAL_IMPORT_PATH ""
#endif

namespace {

void configureQmlEngine(QQmlApplicationEngine& engine)
{
    const QString appDir = QCoreApplication::applicationDirPath();
    engine.addImportPath(appDir + QStringLiteral("/qml"));
    engine.addImportPath(appDir + QStringLiteral("/qml_modules"));

    const QByteArray materialPathEnv = qgetenv("QT_QML_MATERIAL_IMPORT_PATH");
    const QString materialPath = materialPathEnv.isEmpty()
        ? QStringLiteral(QT_QML_MATERIAL_IMPORT_PATH)
        : QString::fromLocal8Bit(materialPathEnv);
    if (!materialPath.isEmpty()) {
        const QString resolved = QDir::isAbsolutePath(materialPath)
            ? materialPath
            : (appDir + QLatin1Char('/') + materialPath);
        engine.addImportPath(resolved);
    }
}

void wireEngineLogging(QQmlApplicationEngine& engine, QCoreApplication& app)
{
    QObject::connect(
        &engine,
        &QQmlEngine::warnings,
        &app,
        [](const QList<QQmlError>& errors) {
            for (const QQmlError& error : errors)
                arachnel::logQmlWarning(error.url(), error.line(), error.column(),
                                        error.description());
        });

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() {
            fprintf(stderr, "Failed to load arachnel QML entry point\n");
            fflush(stderr);
            QCoreApplication::exit(1);
        },
        Qt::QueuedConnection);
}

void applyTranslations(QQmlApplicationEngine& engine, QCoreApplication& app)
{
    auto& core = arachnel::core::CoreController::instance();
    auto& translations = arachnel::core::TranslationService::instance();
    translations.setEngine(&engine);
    translations.applyLanguage(core.settings()->uiLanguage());

    QObject::connect(core.settings(), &arachnel::core::SettingsStore::uiLanguageChanged, &app,
                     [&translations, &core]() {
                         translations.applyLanguage(core.settings()->uiLanguage());
                         core.jobs()->refreshLocalizedText();
                     });
}

void logCloseStep(const char* step, QElapsedTimer& timer)
{
    arachnel::logDiagnostic(
        QStringLiteral("close: %1 %2 ms").arg(QLatin1String(step)).arg(timer.restart()));
}

} // namespace

int main(int argc, char* argv[])
{
#if defined(__linux__)
    arachnel::preparePackagedXcbFallback();
#endif
#if !defined(Q_OS_WIN)
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif
    QThreadPool::globalInstance()->setExpiryTimeout(5000);

    arachnel::configureApplicationIdentity();

    const bool crashDialogMode = arachnel::isCrashDialogMode(argc, argv);

    arachnel::installCrashLogging();
    arachnel::logRunStarted(argc, argv);

    const QIcon windowIcon = []() {
        QIcon icon;
        for (const int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
            icon.addFile(QStringLiteral(":/icons/%1.png").arg(size), QSize(size, size));
        }
        return icon;
    }();
    if (!windowIcon.isNull())
        app.setWindowIcon(windowIcon);

    arachnel::core::registerCoreTypes();
    QPixmapCache::setCacheLimit(24 * 1024);

    arachnel::SingleInstanceGuard* singleInstance = nullptr;
    if (!crashDialogMode) {
        arachnel::registerGameDeepLinkProtocol();

        singleInstance = new arachnel::SingleInstanceGuard(&app);
        const QString launchLink = arachnel::findDeepLinkArgument(app.arguments());
        if (!singleInstance->tryBecomePrimary()) {
            singleInstance->forwardToPrimary(launchLink);
            return 0;
        }

        QObject::connect(singleInstance, &arachnel::SingleInstanceGuard::messageReceived, &app,
                         [](const QString& url) {
                             arachnel::core::CoreController::instance().requestDeepLink(url);
                         });

        if (!launchLink.isEmpty())
            arachnel::core::CoreController::instance().requestDeepLink(launchLink);
    }

    int exitCode = 1;
    QElapsedTimer closeTimer;
    {
        // Catalog download / snapshot read runs on worker threads while the QML engine below loads.
        if (!crashDialogMode)
            arachnel::core::CoreController::instance().startCatalogLoadEarly();
        QQmlApplicationEngine engine;
        configureQmlEngine(engine);
        wireEngineLogging(engine, app);

        if (!crashDialogMode) {
            if (auto* guiApp = qobject_cast<QGuiApplication*>(&app))
                guiApp->setQuitOnLastWindowClosed(true);
            QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, []() {
                arachnel::markApplicationShuttingDown();
            });
        } else {
            arachnel::core::CoreController::setCrashReporterMode(true);
            if (auto* guiApp = qobject_cast<QGuiApplication*>(&app))
                guiApp->setQuitOnLastWindowClosed(true);
            QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, []() {
                arachnel::markApplicationShuttingDown();
            });
        }

        if (crashDialogMode)
            engine.loadFromModule(QStringLiteral("arachnel"), QStringLiteral("CrashReportWindow"));
        else
            engine.loadFromModule(QStringLiteral("arachnel"), QStringLiteral("Main"));

        if (!crashDialogMode) {
            if (!engine.rootObjects().isEmpty()) {
                QObject* root = engine.rootObjects().first();
                arachnel::installSnapLayoutsFilter(qobject_cast<QWindow*>(root),
                                                   root->findChild<QObject*>(QStringLiteral("appTitleBar")));
#if defined(Q_OS_WIN)
                // A minimized launcher is not being looked at: hand its idle pages (the catalog
                // rows, decoded covers, QML caches) back to the OS. They fault back in on demand.
                if (auto* window = qobject_cast<QWindow*>(root)) {
                    QObject::connect(window, &QWindow::visibilityChanged, window,
                                     [window](QWindow::Visibility visibility) {
                                         if (visibility != QWindow::Minimized)
                                             return;
                                         QTimer::singleShot(3000, window, [window]() {
                                             if (window->visibility() == QWindow::Minimized) {
                                                 SetProcessWorkingSetSize(GetCurrentProcess(),
                                                                          static_cast<SIZE_T>(-1),
                                                                          static_cast<SIZE_T>(-1));
                                             }
                                         });
                                     });
                }
#endif
            }
            applyTranslations(engine, app);
            QTimer::singleShot(0, &app, []() { arachnel::startHangWatchdog(); });
            const QStringList args = app.arguments();
            const int updateAt = args.indexOf(QStringLiteral("--update"));
            if (updateAt >= 0 && updateAt + 1 < args.size()) {
                const QString entryId = args.at(updateAt + 1);
                QTimer::singleShot(12000, [entryId]() {
                    arachnel::core::CoreController::instance().updateCatalogEntry(entryId);
                });
            }
        }

        exitCode = app.exec();

        // Tear down QML while Core is still alive, then shut Core down, then
        // destroy the engine. Destroying QQmlEngine while plugins/sessions are
        // mid-teardown caused free(): invalid size on Linux (NixOS AppImage).
        arachnel::markApplicationShuttingDown();
        closeTimer.start();
        const QList<QObject*> roots = engine.rootObjects();
        for (QObject* root : roots)
            delete root;
        engine.clearComponentCache();
        logCloseStep("window", closeTimer);

        if (!crashDialogMode)
            arachnel::core::CoreController::instance().prepareShutdown();
        closeTimer.restart();
    }
    logCloseStep("qml engine", closeTimer);
    arachnel::core::CoreController::destroyInstance();
    logCloseStep("core", closeTimer);

    arachnel::logRunFinished(exitCode);
    return exitCode;
}
