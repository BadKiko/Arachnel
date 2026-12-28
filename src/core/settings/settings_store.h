#pragma once

#include "source_plugin_model.h"
#include "storage_library.h"
#include "storage_library_model.h"
#include "bookmark_entry.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVector>

namespace arachnel::core {

class ProtonManager;

class SettingsStore : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString libraryRoot READ libraryRoot WRITE setLibraryRoot NOTIFY libraryRootChanged)
    Q_PROPERTY(QString downloadsRoot READ downloadsRoot WRITE setDownloadsRoot NOTIFY downloadsRootChanged)
    Q_PROPERTY(StorageLibraryModel* storageLibraries READ storageLibraries CONSTANT)
    Q_PROPERTY(int maxConcurrentDownloads READ maxConcurrentDownloads WRITE setMaxConcurrentDownloads
                   NOTIFY maxConcurrentDownloadsChanged)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY
                   autoCheckUpdatesChanged)
    Q_PROPERTY(bool autoInstallUpdates READ autoInstallUpdates WRITE setAutoInstallUpdates NOTIFY
                   autoInstallUpdatesChanged)
    Q_PROPERTY(bool autoCheckAppUpdates READ autoCheckAppUpdates WRITE setAutoCheckAppUpdates NOTIFY
                   autoCheckAppUpdatesChanged)
    Q_PROPERTY(bool includeAppPreReleases READ includeAppPreReleases WRITE setIncludeAppPreReleases
                   NOTIFY includeAppPreReleasesChanged)
    Q_PROPERTY(QString uiLanguage READ uiLanguage WRITE setUiLanguage NOTIFY uiLanguageChanged)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted WRITE setOnboardingCompleted NOTIFY
                   onboardingCompletedChanged)
    Q_PROPERTY(bool showAdultContent READ showAdultContent WRITE setShowAdultContent NOTIFY
                   showAdultContentChanged)
    Q_PROPERTY(QString globalLaunchArgs READ globalLaunchArgs WRITE setGlobalLaunchArgs NOTIFY
                   globalLaunchArgsChanged)
    Q_PROPERTY(QString defaultProtonId READ defaultProtonId WRITE setDefaultProtonId NOTIFY
                   defaultProtonIdChanged)
    Q_PROPERTY(QStringList protonPriority READ protonPriority WRITE setProtonPriority NOTIFY
                   protonPriorityChanged)
    Q_PROPERTY(QStringList bookmarkedEntryIds READ bookmarkedEntryIds NOTIFY bookmarkedEntryIdsChanged)
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarkedEntryIdsChanged)

public:
    explicit SettingsStore(QObject* parent = nullptr);

    QString libraryRoot() const { return m_libraryRoot; }
    QString downloadsRoot() const { return m_downloadsRoot; }
    int maxConcurrentDownloads() const { return m_maxConcurrentDownloads; }
    bool autoCheckUpdates() const { return m_autoCheckUpdates; }
    bool autoInstallUpdates() const { return m_autoInstallUpdates; }
    bool autoCheckAppUpdates() const { return m_autoCheckAppUpdates; }
    bool includeAppPreReleases() const { return m_includeAppPreReleases; }
    QString uiLanguage() const { return m_uiLanguage; }
    bool onboardingCompleted() const { return m_onboardingCompleted; }
    /** Show games with nudity / sexual content in the catalog. Off for new installs. */
    bool showAdultContent() const { return m_showAdultContent; }
    QString globalLaunchArgs() const { return m_globalLaunchArgs; }
    QString defaultProtonId() const { return m_defaultProtonId; }
    QStringList protonPriority() const { return m_protonPriority; }
    Q_INVOKABLE bool gameProtonWineD3D(const QString& gameId) const;
    Q_INVOKABLE void setGameProtonWineD3D(const QString& gameId, bool enabled);
    QStringList bookmarkedEntryIds() const;
    QVariantList bookmarks() const;
    QString legacyProtonPath() const { return m_legacyProtonPath; }
    StorageLibraryModel* storageLibraries() { return &m_storageLibraries; }
    const StorageLibraryModel* storageLibraries() const { return &m_storageLibraries; }

    QVector<SourcePluginInfo> sources() const { return m_sources; }
    void setSources(QVector<SourcePluginInfo> sources);
    void persistSources(QVector<SourcePluginInfo> sources);
    QString catalogUrlForSource(const QString& sourceId) const;

    QHash<QString, bool> pluginEnabledStates() const { return m_pluginEnabledStates; }
    void setPluginEnabledStates(QHash<QString, bool> states);
    bool pluginEnabled(const QString& id, bool defaultValue = true) const;

    QString resolvedLibraryRoot() const;
    QString resolvedDownloadsRoot() const;
    QString resolvedLibraryRoot(const QString& libraryId) const;
    QString resolvedDownloadsRoot(const QString& libraryId) const;
    QString defaultLibraryId() const;
    QString gameDirFor(const QString& libraryId, const QString& gameId) const;

    void syncLegacyRootsFromLibrary(const StorageLibrary& library);

    void setLibraryRoot(const QString& path);
    void setDownloadsRoot(const QString& path);
    void setMaxConcurrentDownloads(int count);
    void setAutoCheckUpdates(bool enabled);
    void setAutoInstallUpdates(bool enabled);
    void setAutoCheckAppUpdates(bool enabled);
    void setIncludeAppPreReleases(bool enabled);
    void setUiLanguage(const QString& languageCode);
    void setOnboardingCompleted(bool completed);
    void setShowAdultContent(bool show);
    void setGlobalLaunchArgs(const QString& args);
    void setDefaultProtonId(const QString& id);
    void setProtonPriority(const QStringList& ids);
    void promoteProtonInPriority(const QString& id);
    void setBookmarkedEntryIds(const QStringList& ids);
    Q_INVOKABLE bool isBookmarked(const QString& entryId) const;
    Q_INVOKABLE void toggleBookmark(const QString& entryId, const QString& title = {},
                                    const QString& coverUrl = {}, const QString& sourceName = {});
    Q_INVOKABLE void upsertBookmarkSnapshot(const QString& entryId, const QString& title,
                                            const QString& coverUrl, const QString& sourceName);
    void clearLegacyProtonPath();

    QString resolvedProtonId(const QString& gameProtonId, class ProtonManager& manager) const;

    /// Last Arachnel version that completed official-plugin auto-update.
    QString lastLaunchedAppVersion() const { return m_lastLaunchedAppVersion; }
    void setLastLaunchedAppVersion(const QString& version);

    void load();
    void save();

signals:
    void libraryRootChanged();
    void downloadsRootChanged();
    void sourcesChanged();
    void maxConcurrentDownloadsChanged();
    void autoCheckUpdatesChanged();
    void autoInstallUpdatesChanged();
    void autoCheckAppUpdatesChanged();
    void includeAppPreReleasesChanged();
    void uiLanguageChanged();
    void onboardingCompletedChanged();
    void showAdultContentChanged();
    void globalLaunchArgsChanged();
    void defaultProtonIdChanged();
    void protonPriorityChanged();
    void gameProtonWineD3DChanged();
    void bookmarkedEntryIdsChanged();
    void pluginStatesChanged();

private:
    void ensureDefaultStorageLibraries();

    QString m_libraryRoot;
    QString m_downloadsRoot;
    int m_maxConcurrentDownloads = 2;
    bool m_autoCheckUpdates = true;
    bool m_autoInstallUpdates = false;
    bool m_autoCheckAppUpdates = true;
    bool m_includeAppPreReleases = false;
    QString m_uiLanguage = QStringLiteral("en");
    bool m_onboardingCompleted = false;
    bool m_showAdultContent = false;
    QString m_globalLaunchArgs;
    QString m_defaultProtonId;
    QStringList m_protonPriority;
    QSet<QString> m_protonWineD3DGames;
    QVector<BookmarkEntry> m_bookmarks;
    QString m_legacyProtonPath;
    QString m_lastLaunchedAppVersion;
    QVector<SourcePluginInfo> m_sources;
    QHash<QString, bool> m_pluginEnabledStates;
    StorageLibraryModel m_storageLibraries;
};

} // namespace arachnel::core
