#pragma once

#include "install_kind.h"

#include <QString>

namespace arachnel::core {

inline bool installRequiresProton(bool ownsDownload, bool installerSelected, InstallKind kind)
{
    return ownsDownload || (installerSelected && kind == InstallKind::Installer);
}

inline bool executableRequiresProton(bool linuxHost, const QString& executable)
{
    return linuxHost && executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive);
}

} // namespace arachnel::core
