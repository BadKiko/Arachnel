#pragma once

#include "plugin_interface.h"

// Plugin strings may point into the plugin DLL (QStringLiteral), and a plain copy shares that data.
// Deep-copy every value that can outlive the call, before the library can be unloaded.
namespace arachnel::core {

inline QString detachedCopy(const QString& value)
{
    return value.isNull() ? QString() : QString(value.constData(), value.size());
}

inline QStringList detachedCopy(const QStringList& values)
{
    QStringList copy;
    copy.reserve(values.size());
    for (const QString& value : values)
        copy.append(detachedCopy(value));
    return copy;
}

inline CatalogComponent detachedCopy(CatalogComponent value)
{
    value.id = detachedCopy(value.id);
    value.title = detachedCopy(value.title);
    value.magnetUris = detachedCopy(value.magnetUris);
    value.downloadUrl = detachedCopy(value.downloadUrl);
    value.referer = detachedCopy(value.referer);
    value.getfileUrl = detachedCopy(value.getfileUrl);
    value.fileSize = detachedCopy(value.fileSize);
    value.uploadDate = detachedCopy(value.uploadDate);
    value.coverUrl = detachedCopy(value.coverUrl);
    value.screenshotUrls = detachedCopy(value.screenshotUrls);
    return value;
}

inline QVector<CatalogComponent> detachedCopy(const QVector<CatalogComponent>& values)
{
    QVector<CatalogComponent> copy;
    copy.reserve(values.size());
    for (const CatalogComponent& value : values)
        copy.append(detachedCopy(value));
    return copy;
}

inline InstallResult detachedCopy(InstallResult value)
{
    value.installPath = detachedCopy(value.installPath);
    value.error = detachedCopy(value.error);
    return value;
}

inline InstallAnalysis detachedCopy(InstallAnalysis value)
{
    value.methodId = detachedCopy(value.methodId);
    value.detail = detachedCopy(value.detail);
    return value;
}

inline OwnedDownloadProgress detachedCopy(OwnedDownloadProgress value)
{
    value.detail = detachedCopy(value.detail);
    value.status = detachedCopy(value.status);
    return value;
}

inline GameLaunchOption detachedCopy(GameLaunchOption value)
{
    value.id = detachedCopy(value.id);
    value.title = detachedCopy(value.title);
    value.executable = detachedCopy(value.executable);
    value.workingDirectory = detachedCopy(value.workingDirectory);
    value.arguments = detachedCopy(value.arguments);
    value.type = detachedCopy(value.type);
    return value;
}

inline QVector<GameLaunchOption> detachedCopy(const QVector<GameLaunchOption>& values)
{
    QVector<GameLaunchOption> copy;
    copy.reserve(values.size());
    for (const GameLaunchOption& value : values)
        copy.append(detachedCopy(value));
    return copy;
}

inline LaunchInfo detachedCopy(LaunchInfo value)
{
    value.executable = detachedCopy(value.executable);
    value.workingDirectory = detachedCopy(value.workingDirectory);
    value.arguments = detachedCopy(value.arguments);
    value.argumentsPrefix = detachedCopy(value.argumentsPrefix);
    value.wineDllOverrides = detachedCopy(value.wineDllOverrides);
    QHash<QString, QString> env;
    env.reserve(value.environmentExtras.size());
    for (auto it = value.environmentExtras.constBegin(); it != value.environmentExtras.constEnd();
         ++it) {
        env.insert(detachedCopy(it.key()), detachedCopy(it.value()));
    }
    value.environmentExtras = std::move(env);
    return value;
}

} // namespace arachnel::core
