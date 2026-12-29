#pragma once

#include "catalog_types.h"

#include <QHash>
#include <QRandomGenerator>
#include <QSet>

namespace arachnel::core {

inline bool catalogWarmEntryAllowed(const CatalogEntry& entry, bool showAdult)
{
    return showAdult || !entry.adult;
}

inline bool discoverEntryAllowed(const QVector<CatalogEntry>& entries, const QHash<QString, int>& index,
                                 const QString& id, bool showAdult)
{
    const auto it = index.constFind(id);
    if (it == index.cend() || it.value() < 0 || it.value() >= entries.size())
        return false;
    const CatalogEntry& entry = entries.at(it.value());
    return entry.id == id && (showAdult || !entry.adult);
}

inline QStringList randomDiscoverEntryIds(const QVector<CatalogEntry>& entries, int count,
                                          const QStringList& exclude, bool showAdult)
{
    QStringList out;
    if (count <= 0 || entries.isEmpty())
        return out;
    const QSet<QString> skip(exclude.cbegin(), exclude.cend());
    QSet<QString> picked;
    // Bounded work even for a large catalog or an almost entirely excluded catalog.
    for (int tries = 0; tries < count * 20 && out.size() < count; ++tries) {
        const CatalogEntry& entry = entries.at(QRandomGenerator::global()->bounded(entries.size()));
        if ((!showAdult && entry.adult) || entry.steamAppId.isEmpty() || entry.title.isEmpty()
            || skip.contains(entry.id) || picked.contains(entry.id))
            continue;
        picked.insert(entry.id);
        out.append(entry.id);
    }
    return out;
}

} // namespace arachnel::core
