#include "plugin_api.h"

#include <cstdlib>
#include <cstring>

using namespace arachnel::core;

namespace {

// Every string is a literal on purpose: its data lives inside this library.
class FakePlugin : public ISourcePlugin
{
public:
    QString id() const override { return QStringLiteral("fake"); }
    QString name() const override { return QStringLiteral("Fake source"); }
    QString description() const override { return QStringLiteral("Fake description"); }
    QString version() const override { return QStringLiteral("9.9.9"); }
    QStringList capabilities() const override { return {QStringLiteral("owns_download")}; }
    QVector<CatalogEntry> catalog() const override { return {}; }
    QVector<CatalogEntry> search(const QString&) const override { return {}; }
    std::optional<CatalogEntry> entryById(const QString&) const override { return std::nullopt; }

    InstallResult installFromDownload(const InstallContext&) const override
    {
        return {false, QStringLiteral("C:/fake/game"), QStringLiteral("Fake install error")};
    }

    InstallResult startOwnedDownload(
        const InstallContext&,
        const std::function<void(const OwnedDownloadProgress&)>& onProgress) const override
    {
        OwnedDownloadProgress progress;
        progress.detail = QStringLiteral("Fake progress detail");
        progress.status = QStringLiteral("downloading");
        onProgress(progress);
        return {true, QStringLiteral("C:/fake/owned"), {}};
    }

    InstallAnalysis analyzeDownload(const InstallContext&) const override { return {}; }
    InstallAnalysis analyzeFileNames(const QStringList&) const override { return {}; }
    std::optional<QString> detectUpdate(const LibraryGame&, const CatalogEntry&) const override
    {
        return std::nullopt;
    }
    LaunchInfo launchInfo(const LibraryGame&) const override
    {
        LaunchInfo info;
        info.executable = QStringLiteral("C:/fake/game/bin/game.exe");
        info.workingDirectory = QStringLiteral("C:/fake/game");
        info.arguments = {QStringLiteral("--windowed"), QStringLiteral("--skip-intro")};
        info.argumentsPrefix = {QStringLiteral("env"), QStringLiteral("TEST=1")};
        info.wineDllOverrides = QStringLiteral("winmm=n,b");
        info.environmentExtras.insert(QStringLiteral("FAKE_KEY"), QStringLiteral("FAKE_VAL"));
        return info;
    }
};

} // namespace

extern "C" {

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_catalog_entry_size()
{
    return static_cast<int>(sizeof(CatalogEntry));
}

ARACHNEL_PLUGIN_EXPORT ISourcePlugin* arachnel_plugin_create(const char*)
{
    return new FakePlugin;
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_destroy(ISourcePlugin* plugin)
{
    delete plugin;
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_catalog_json(ISourcePlugin*, char** out, size_t* len)
{
    static const char kJson[] = "{}";
    *out = static_cast<char*>(std::malloc(sizeof(kJson)));
    std::memcpy(*out, kJson, sizeof(kJson));
    *len = sizeof(kJson) - 1;
    return 0;
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_catalog_json_free(char* p)
{
    std::free(p);
}

} // extern "C"
