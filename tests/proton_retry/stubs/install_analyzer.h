#pragma once
#include "install_analysis.h"
#include "plugin_interface.h"
namespace arachnel::core { struct InstallPlan { InstallAnalysis analysis; QString installerPluginId; ISourcePlugin* installerPlugin=nullptr; bool needsUserInput=false; }; class InstallAnalyzer { public: InstallKind kind=InstallKind::Installer; bool enabled=true; InstallPlan resolveDownload(const InstallContext&) const {InstallPlan p; p.analysis.kind=kind; p.installerPlugin=enabled ? reinterpret_cast<ISourcePlugin*>(quintptr(1)) : nullptr; return p;} }; }