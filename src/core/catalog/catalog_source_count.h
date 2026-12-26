#pragma once

#include "catalog_types.h"

#include <QHash>

namespace arachnel::core {

inline int catalogSourceCount(const QString& id, const QHash<QString, int>& counts,
                              const QHash<QString, QVector<CatalogEntry>>& catalogs)
{
    if (id.isEmpty())
        return -1;
    const auto catalog = catalogs.constFind(id);
    if (catalog != catalogs.cend() && !catalog.value().isEmpty())
        return catalog.value().size();
    return counts.value(id, catalog != catalogs.cend() ? 0 : -1);
}

} // namespace arachnel::core
