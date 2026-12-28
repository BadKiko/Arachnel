#pragma once

#include "library_model.h"
#include "plugin_interface.h"
#include "settings_store.h"

#include <QProcessEnvironment>
#include <QStringList>

namespace arachnel::core {

class ProtonManager;

struct ResolvedLaunch {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QProcessEnvironment environment;
};

QStringList splitLaunchArguments(const QString& text);
QString effectiveLaunchExecutable(const LaunchInfo& pluginInfo, const LibraryGame& game);
bool launchRequiresProton(const QString& executable);

ResolvedLaunch resolveLaunch(const LaunchInfo& pluginInfo, const LibraryGame& game,
                             const SettingsStore& settings, ProtonManager* protonManager = nullptr);

} // namespace arachnel::core
