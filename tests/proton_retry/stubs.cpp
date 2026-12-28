#include "install_session_service.h"

namespace arachnel::core {

QStringList installedAddonIds;
qint64 parseSizeLabelBytes(const QString&) { return 0; }
QString repairCatalogEntryId(const QString& id) { return id; }

void InstallSessionService::commitInstalledCatalogGame(const CatalogEntry&, const QString&,
                                                        const QString&, const QString&,
                                                        const QString&, InstallKind)
{
}

void InstallSessionService::startPluginAddonInstall(const CatalogEntry&, const CatalogComponent& addon,
                                                     const QString&, const QString&,
                                                     const QString&, std::function<void(bool)>)
{
    installedAddonIds.append(addon.id);
}

} // namespace arachnel::core
