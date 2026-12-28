#pragma once

#include <QProcessEnvironment>

namespace arachnel::core {

inline void applyProtonWineD3D(QProcessEnvironment& environment, bool enabled)
{
    if (enabled)
        environment.insert(QStringLiteral("PROTON_USE_WINED3D"), QStringLiteral("1"));
}

} // namespace arachnel::core
