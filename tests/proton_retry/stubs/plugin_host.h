#pragma once
#include "plugin_interface.h"
#include <functional>
namespace arachnel::core { class PluginHost {public: int calls=0; QString path; std::function<void(const InstallResult&)> finish; void runInstallAsync(ISourcePlugin*, const InstallContext& c, std::function<void(const InstallResult&)> done) {++calls;path=c.downloadPath;finish=std::move(done);} }; }