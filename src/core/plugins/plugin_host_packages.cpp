#include "plugin_host.h"

#include "crash_log.h"
#include "catalog_types.h"
#include "file_utils.h"

#include "plugin_api.h"
#include "plugin_archive_tools.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arachnel::core {

#include "plugin_host_helpers.h"

bool PluginHost::extractArachArchive(const QString& archivePath, const QString& destDir,
                                     QString* errorOut)
{
    QDir().mkpath(destDir);

    if (!isZipArchive(archivePath)) {
        if (errorOut) {
            *errorOut = QCoreApplication::translate(
                "Core", "Invalid plugin file. Choose a plugin package (.arach)");
        }
        return false;
    }

    QProcess process;
#if defined(Q_OS_WIN)
    // Prefer ZipFile: Expand-Archive rejects non-.zip extensions even when content is ZIP.
    process.setProgram(QStringLiteral("powershell"));
    const QString escapedArchive = escapePowerShellSingleQuotedLiteral(archivePath);
    const QString escapedDest = escapePowerShellSingleQuotedLiteral(destDir);
    process.setArguments({
        QStringLiteral("-NoProfile"),
        QStringLiteral("-ExecutionPolicy"),
        QStringLiteral("Bypass"),
        QStringLiteral("-Command"),
        QStringLiteral(
            "Add-Type -AssemblyName System.IO.Compression.FileSystem; "
            "[System.IO.Compression.ZipFile]::ExtractToDirectory('%1', '%2')")
            .arg(escapedArchive, escapedDest),
    });
#else
    const ExtractorCommand command = unixExtractorCommand(
        archivePath, destDir,
        [](const QString& name) { return QStandardPaths::findExecutable(name); });
    if (command.program.isEmpty()) {
        if (errorOut) {
            *errorOut = QCoreApplication::translate(
                "Core", "Cannot unpack the plugin. Install unzip, bsdtar, python3 or 7z");
        }
        return false;
    }
    // The AppImage's older libraries break host tools.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("LD_LIBRARY_PATH"));
    environment.remove(QStringLiteral("PYTHONHOME"));
    environment.remove(QStringLiteral("PYTHONPATH"));
    process.setProcessEnvironment(environment);
    process.setProgram(command.program);
    process.setArguments(command.arguments);
#endif

    process.start();
    if (!process.waitForStarted(15000)) {
        if (errorOut) {
            *errorOut = QCoreApplication::translate("Core", "Could not start archive extraction");
        }
        return false;
    }
    // Keep the UI event loop alive while the extractor works (large .arach packages).
    qint64 waitedMs = 0;
    while (!process.waitForFinished(100)) {
        waitedMs += 100;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        if (waitedMs >= 300000) {
            process.kill();
            if (errorOut)
                *errorOut = QCoreApplication::translate("Core", "Archive extraction timed out");
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (errorOut) {
            const QByteArray stderrBytes = process.readAllStandardError();
            QString stderrText = QString::fromUtf8(stderrBytes).trimmed();
            if (stderrText.isEmpty() || stderrText.contains(QChar(0xFFFD)))
                stderrText = QString::fromLocal8Bit(stderrBytes).trimmed();
            *errorOut = stderrText.isEmpty()
                            ? QCoreApplication::translate("Core",
                                                          "Archive extraction failed (code %1)")
                                  .arg(process.exitCode())
                            : stderrText;
        }
        return false;
    }
    return true;
}

bool PluginHost::findPluginBundleRoot(const QString& extractedDir, QString* bundleRootOut)
{
    const QString directManifest = extractedDir + QStringLiteral("/plugin.json");
    if (QFile::exists(directManifest)) {
        *bundleRootOut = extractedDir;
        return true;
    }

    QDir dir(extractedDir);
    const QStringList children = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (children.size() == 1) {
        const QString nested = dir.absoluteFilePath(children.constFirst());
        if (QFile::exists(nested + QStringLiteral("/plugin.json"))) {
            *bundleRootOut = nested;
            return true;
        }
    }

    QDirIterator it(extractedDir, {QStringLiteral("plugin.json")}, QDir::Files,
                    QDirIterator::Subdirectories);
    if (it.hasNext()) {
        *bundleRootOut = QFileInfo(it.next()).absolutePath();
        return true;
    }
    return false;
}

bool PluginHost::installFromArach(const QString& archivePath)
{
    m_lastError.clear();
    m_installPostponed = false;

    QFileInfo archiveInfo(archivePath);
    if (!archiveInfo.exists() || !archiveInfo.isFile()) {
        m_lastError = QCoreApplication::translate("Core", "File not found: %1").arg(archivePath);
        return false;
    }
    if (archiveInfo.suffix().compare(QStringLiteral("arach"), Qt::CaseInsensitive) != 0) {
        m_lastError = QCoreApplication::translate("Core", "Only .arach packages are supported");
        return false;
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        m_lastError = QCoreApplication::translate("Core", "Failed to create temporary folder");
        return false;
    }

    QString extractError;
    if (!extractArachArchive(archiveInfo.absoluteFilePath(), tempDir.path(), &extractError)) {
        m_lastError = extractError;
        return false;
    }

    QString bundleRoot;
    if (!findPluginBundleRoot(tempDir.path(), &bundleRoot)) {
        m_lastError = QCoreApplication::translate("Core", "Archive has no plugin.json");
        return false;
    }

    QFile manifestFile(bundleRoot + QStringLiteral("/plugin.json"));
    if (!manifestFile.open(QIODevice::ReadOnly)) {
        m_lastError = QCoreApplication::translate("Core", "Failed to read plugin.json");
        return false;
    }

    const QJsonObject manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    const QString id = manifest.value(QStringLiteral("id")).toString();
    const QString libraryBase = manifest.value(QStringLiteral("library")).toString();
    if (id.isEmpty() || libraryBase.isEmpty()) {
        m_lastError = QCoreApplication::translate("Core", "Invalid plugin.json");
        return false;
    }

    if (resolveLibraryFile(bundleRoot, libraryBase).isEmpty()) {
        m_lastError = QCoreApplication::translate("Core", "Package is missing library %1").arg(
            platformLibraryName(libraryBase));
        return false;
    }

    const QString pluginsRoot = writablePluginsDir();
    if (pluginsRoot.isEmpty()) {
        m_lastError = QCoreApplication::translate("Core", "Failed to create plugin folder");
        return false;
    }

    const QString targetRoot = pluginsRoot + QLatin1Char('/') + id;
    const QString stagingRoot = targetRoot + QStringLiteral(".staging");
    const QString backupRoot = targetRoot + QStringLiteral(".bak");

    // Build into staging first so a failed install never deletes the working plugin.
    removePathRecursive(stagingRoot);
    removePathRecursive(backupRoot);
    if (!QDir().mkpath(stagingRoot)) {
        m_lastError = QCoreApplication::translate("Core", "Failed to create plugin folder");
        return false;
    }

    auto copyTree = [](const QString& srcRoot, const QString& dstRoot, QString* errorOut) -> bool {
        QDir bundleDir(srcRoot);
        const QStringList files = bundleDir.entryList(QDir::Files);
        for (const QString& fileName : files) {
            if (!QFile::copy(bundleDir.absoluteFilePath(fileName),
                             dstRoot + QLatin1Char('/') + fileName)) {
                if (errorOut)
                    *errorOut = QCoreApplication::translate("Core", "Failed to copy %1").arg(fileName);
                return false;
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }

        const QStringList subdirs = bundleDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& subdir : subdirs) {
            const QString srcSubdir = bundleDir.absoluteFilePath(subdir);
            const QString dstSubdir = dstRoot + QLatin1Char('/') + subdir;
            QDirIterator it(srcSubdir, QDir::Files, QDirIterator::Subdirectories);
            int copied = 0;
            while (it.hasNext()) {
                it.next();
                const QString relativePath = QDir(srcSubdir).relativeFilePath(it.filePath());
                const QString destination = dstSubdir + QLatin1Char('/') + relativePath;
                if (!QDir().mkpath(QFileInfo(destination).path())) {
                    if (errorOut)
                        *errorOut =
                            QCoreApplication::translate("Core", "Failed to create plugin folder");
                    return false;
                }
                if (!QFile::copy(it.filePath(), destination)) {
                    if (errorOut)
                        *errorOut =
                            QCoreApplication::translate("Core", "Failed to copy %1").arg(relativePath);
                    return false;
                }
                if ((++copied % 8) == 0)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            }
        }
        return true;
    };

    QString copyError;
    if (!copyTree(bundleRoot, stagingRoot, &copyError)) {
        m_lastError = copyError;
        removePathRecursive(stagingRoot);
        return false;
    }

    // Extraction and copying pumped events, so a worker may have started since the caller checked.
    // Waiting for it here would freeze the window.
    if (m_unloadBlocked && m_unloadBlocked()) {
        m_installPostponed = true;
        removePathRecursive(stagingRoot);
        return false;
    }

    // Unlock only this plugin's library before replacing files (do not tear down
    // every other source - that destroyed FreeTP's catalog and crashed on Linux).
    if (m_beforeUnload)
        m_beforeUnload(false);
    // The hook can invoke callbacks that start work or shut down the controller.
    if (m_unloadBlocked && m_unloadBlocked()) {
        m_installPostponed = true;
        removePathRecursive(stagingRoot);
        return false;
    }
    unloadPlugin(id);

    if (QDir(targetRoot).exists()) {
        if (!QDir().rename(targetRoot, backupRoot)) {
            // Fallback when rename across volumes / locks fails.
            if (!copyPathRecursive(targetRoot, backupRoot, &copyError)
                || !removePathRecursive(targetRoot, &copyError)) {
                m_lastError = QCoreApplication::translate("Core", "Failed to replace existing plugin");
                if (!copyError.isEmpty())
                    m_lastError += QStringLiteral(": ") + copyError;
                removePathRecursive(stagingRoot);
                if (!loadPluginById(id))
                    logDiagnostic(QStringLiteral("Plugin restore after failed replace: %1 not loaded")
                                      .arg(id));
                emit pluginsChanged();
                return false;
            }
        }
    }

    if (!QDir().rename(stagingRoot, targetRoot)) {
        if (!copyPathRecursive(stagingRoot, targetRoot, &copyError)) {
            m_lastError = QCoreApplication::translate("Core", "Failed to install plugin files");
            if (!copyError.isEmpty())
                m_lastError += QStringLiteral(": ") + copyError;
            removePathRecursive(stagingRoot);
            if (QDir(backupRoot).exists())
                QDir().rename(backupRoot, targetRoot);
            if (!loadPluginById(id))
                logDiagnostic(QStringLiteral("Plugin restore after failed install: %1 not loaded")
                                  .arg(id));
            emit pluginsChanged();
            return false;
        }
        removePathRecursive(stagingRoot);
    }

    removePathRecursive(backupRoot);

    // Only reload this plugin - full scan() would unloadAll() and tear down every other
    // source (FreeTP CatalogEntry dtor / UAF; issues #25-27, #29).
    if (!loadPluginDir(targetRoot)) {
        m_lastError = !m_lastLoadRejectReason.isEmpty()
                          ? m_lastLoadRejectReason
                          : QCoreApplication::translate(
                                "Core",
                                "Plugin files were copied but the library failed to load. "
                                "Update Arachnel, or rebuild the plugin for this app version.");
        if (!g_lastPluginLoadError.isEmpty() && !m_lastError.contains(g_lastPluginLoadError))
            m_lastError += QStringLiteral(" (") + g_lastPluginLoadError + QLatin1Char(')');
        emit pluginsChanged();
        return false;
    }

    emit pluginsChanged();
    return true;
}

bool PluginHost::uninstallPlugin(const QString& pluginId)
{
    m_lastError.clear();

    const QString id = pluginId.trimmed();
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\'))
        || id == QLatin1String(".") || id == QLatin1String("..")) {
        m_lastError = QCoreApplication::translate("Core", "Invalid plugin id");
        return false;
    }

    // The facade waits asynchronously. Check again on both sides of the hook:
    // callbacks may have started work or shutdown since the last poll.
    const auto removalBlocked = [this]() {
        if (!m_removalBlocked || !m_removalBlocked())
            return false;
        m_lastError = QCoreApplication::translate(
            "Core", "Plugin removal stopped because plugin work is still in progress.");
        return true;
    };
    if (removalBlocked())
        return false;
    if (m_beforeUnload)
        m_beforeUnload(true);
    if (removalBlocked())
        return false;
    unloadPlugin(id);

    bool removedAny = false;
    QStringList roots = pluginSearchRoots();
    if (!roots.contains(writablePluginsDir(), Qt::CaseInsensitive))
        roots.prepend(writablePluginsDir());

    auto tryRemoveDir = [](const QString& path, QString* errorOut) -> bool {
        if (!QDir(path).exists())
            return true;
        // A few retries: Windows can keep the handle briefly after FreeLibrary.
        for (int attempt = 0; attempt < 8; ++attempt) {
            if (attempt > 0) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
#if defined(Q_OS_WIN)
                Sleep(100u * static_cast<DWORD>(attempt));
#else
                QThread::msleep(100u * static_cast<unsigned>(attempt));
#endif
            }
            QString err;
            if (removePathRecursive(path, &err))
                return true;
            if (errorOut)
                *errorOut = err;
        }
        // Last resort: rename out of the way so a fresh install can proceed.
        const QString tombstone =
            path + QStringLiteral(".deleted-")
            + QString::number(QDateTime::currentMSecsSinceEpoch());
        if (QDir().rename(path, tombstone)) {
            removePathRecursive(tombstone); // best-effort; ignore failure
            return true;
        }
        return false;
    };

    for (const QString& root : roots) {
        const QString pluginPath = root + QLatin1Char('/') + id;
        QDir dir(pluginPath);
        if (!dir.exists())
            continue;
        QString err;
        if (!tryRemoveDir(pluginPath, &err)) {
            m_lastError = QCoreApplication::translate("Core", "Could not delete plugin files");
            if (!err.isEmpty())
                m_lastError += QStringLiteral(": ") + err;
            // Best-effort: files may still be there; try loading again.
            loadPluginById(id);
            emit pluginsChanged();
            return false;
        }
        removedAny = true;
    }

    if (!removedAny) {
        m_lastError = QCoreApplication::translate("Core", "Plugin is not installed");
        emit pluginsChanged();
        return false;
    }

    emit pluginsChanged();
    return true;
}

} // namespace arachnel::core
