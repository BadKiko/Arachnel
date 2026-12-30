#include "catalog_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cstring>
#include <QCoreApplication>

namespace arachnel::core {

namespace {

CatalogItemKind itemKindFromString(const QString& value)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QStringLiteral("dlc"))
        return CatalogItemKind::Dlc;
    if (normalized == QStringLiteral("addon") || normalized == QStringLiteral("add-on"))
        return CatalogItemKind::Addon;
    return CatalogItemKind::Game;
}

CatalogComponent parseComponent(const QJsonObject& obj, const QString& sourceId,
                               const QString& parentId)
{
    CatalogComponent component;
    const QString title = obj.value(QStringLiteral("title")).toString();
    component.title = title;
    component.id = obj.value(QStringLiteral("id")).toString();
    if (component.id.isEmpty())
        component.id = slugifyCatalogId(title, sourceId + QStringLiteral("-addon"));
    component.fileSize = obj.value(QStringLiteral("fileSize")).toString();
    component.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
    component.kind = itemKindFromString(obj.value(QStringLiteral("kind")).toString());

    const QString delivery = obj.value(QStringLiteral("delivery")).toString().trimmed().toLower();
    if (delivery == QStringLiteral("direct"))
        component.delivery = ComponentDelivery::Direct;
    else
        component.delivery = ComponentDelivery::Magnet;

    component.referer = obj.value(QStringLiteral("referer")).toString();
    component.getfileUrl = obj.value(QStringLiteral("getfileUrl")).toString();
    component.optional = obj.value(QStringLiteral("optional")).toBool(false);
    component.contentAvailable = obj.value(QStringLiteral("contentAvailable")).toBool(true);
    if (obj.contains(QStringLiteral("hasManifest")))
        component.contentAvailable = obj.value(QStringLiteral("hasManifest")).toBool(true);
    component.coverUrl = obj.value(QStringLiteral("coverUrl")).toString();
    for (const QJsonValue& shot : obj.value(QStringLiteral("screenshotUrls")).toArray()) {
        const QString u = shot.toString().trimmed();
        if (!u.isEmpty())
            component.screenshotUrls.append(u);
    }

    const QJsonArray uris = obj.value(QStringLiteral("uris")).toArray();
    for (const QJsonValue& uri : uris) {
        const QString value = uri.toString();
        if (value.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive))
            component.magnetUris.append(value);
        else if (value.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                 || value.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
            component.downloadUrl = value;
    }

    if (component.id == parentId)
        component.id += QStringLiteral("-component");

    return component;
}

QString joinJsonStringList(const QJsonValue& value)
{
    if (value.isArray()) {
        QStringList parts;
        const QJsonArray arr = value.toArray();
        parts.reserve(arr.size());
        for (const QJsonValue& item : arr) {
            QString s;
            if (item.isString())
                s = item.toString();
            else if (item.isObject())
                s = item.toObject().value(QStringLiteral("description")).toString();
            s = s.trimmed();
            if (!s.isEmpty())
                parts.append(s);
        }
        return parts.join(QStringLiteral(", "));
    }
    return value.toString().trimmed();
}

QString genresFromCatalogObject(const QJsonObject& obj)
{
    QStringList parts;
    const QString genres = joinJsonStringList(obj.value(QStringLiteral("genres")));
    const QString tags = joinJsonStringList(obj.value(QStringLiteral("tags")));
    const QString categories = joinJsonStringList(obj.value(QStringLiteral("categories")));
    if (!genres.isEmpty())
        parts.append(genres);
    if (!tags.isEmpty())
        parts.append(tags);
    if (!categories.isEmpty())
        parts.append(categories);
    return parts.join(QStringLiteral(", "));
}

CatalogEntry parseDownloadObject(const QJsonObject& obj, const QString& sourceId)
{
    CatalogEntry entry;
    const QString title = obj.value(QStringLiteral("title")).toString();
    entry.title = title;
    entry.id = obj.value(QStringLiteral("id")).toString();
    if (entry.id.isEmpty())
        entry.id = slugifyCatalogId(title, sourceId);
    entry.sourceId = sourceId;
    entry.sourcePageUrl = obj.value(QStringLiteral("articleUrl")).toString().trimmed();
    entry.sizeLabel = obj.value(QStringLiteral("fileSize")).toString();
    entry.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
    entry.version = entry.uploadDate.left(10);
    entry.itemKind = itemKindFromString(obj.value(QStringLiteral("kind")).toString());
    entry.parentEntryId = obj.value(QStringLiteral("parentTitle")).toString();
    entry.genres = genresFromCatalogObject(obj);
    entry.adult = obj.value(QStringLiteral("adult")).toBool(false);
    entry.metadataPending = false;
    {
        const QString feedCover = obj.value(QStringLiteral("coverUrl")).toString().trimmed();
        if (feedCover.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            || feedCover.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
            entry.remoteCoverUrl = feedCover;
        } else if (feedCover.startsWith(QStringLiteral("file:"))) {
            entry.coverUrl = feedCover;
        }
    }

    const int rawInstallKind = obj.value(QStringLiteral("installKind")).toInt(-1);
    if (rawInstallKind >= static_cast<int>(InstallKind::PortableArchive)
        && rawInstallKind <= static_cast<int>(InstallKind::FixDownload)) {
        entry.installKind = static_cast<InstallKind>(rawInstallKind);
    }

    const QJsonArray uris = obj.value(QStringLiteral("uris")).toArray();
    for (const QJsonValue& uri : uris)
        entry.magnetUris.append(uri.toString());

    const QJsonArray addons = obj.value(QStringLiteral("addons")).toArray();
    entry.addons.reserve(addons.size());
    for (const QJsonValue& addonValue : addons) {
        entry.addons.append(parseComponent(addonValue.toObject(), sourceId, entry.id));
    }

    return entry;
}

/** Arachnel Ryuu / steamidra relay catalog entry (not Hydra downloads[]). */
CatalogEntry parseRyuuEntryObject(const QJsonObject& obj, const QString& sourceId)
{
    CatalogEntry entry;
    entry.title = obj.value(QStringLiteral("title")).toString();
    entry.id = obj.value(QStringLiteral("id")).toString();
    entry.sourceId = sourceId;
    entry.steamAppId = obj.value(QStringLiteral("steamAppId")).toString();
    {
        const QString feedCover = obj.value(QStringLiteral("coverUrl")).toString().trimmed();
        if (feedCover.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
            || feedCover.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
            entry.remoteCoverUrl = feedCover;
        } else if (feedCover.startsWith(QStringLiteral("file:"))) {
            entry.coverUrl = feedCover;
        }
    }
    entry.description = obj.value(QStringLiteral("description")).toString();
    entry.genres = genresFromCatalogObject(obj);
    entry.sizeLabel = obj.value(QStringLiteral("sizeLabel")).toString();
    if (entry.sizeLabel.isEmpty())
        entry.sizeLabel = obj.value(QStringLiteral("fileSize")).toString();
    entry.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
    entry.version = obj.value(QStringLiteral("version")).toString();
    if (entry.version.isEmpty() && !entry.uploadDate.isEmpty())
        entry.version = entry.uploadDate.left(10);
    entry.itemKind = CatalogItemKind::Game;
    entry.metadataPending = false;
    entry.hasWorkshop = obj.value(QStringLiteral("hasWorkshop")).toBool(false);
    // Optional feed flag: the builder knows the store's content descriptors, the host does not
    // until a game's metadata is fetched.
    entry.adult = obj.value(QStringLiteral("adult")).toBool(false);
    entry.dlcCount = obj.value(QStringLiteral("dlcCount")).toInt(0);
    if (entry.dlcCount <= 0) {
        if (obj.value(QStringLiteral("dlc")).isArray())
            entry.dlcCount = obj.value(QStringLiteral("dlc")).toArray().size();
        else if (obj.value(QStringLiteral("dlc")).isString()) {
            int n = 0;
            for (const QString& part : obj.value(QStringLiteral("dlc")).toString().split(QLatin1Char(','))) {
                if (!part.trimmed().isEmpty())
                    ++n;
            }
            entry.dlcCount = n;
        }
    }

    const int rawInstallKind = obj.value(QStringLiteral("installKind")).toInt(-1);
    if (rawInstallKind >= static_cast<int>(InstallKind::PortableArchive)
        && rawInstallKind <= static_cast<int>(InstallKind::FixDownload)) {
        entry.installKind = static_cast<InstallKind>(rawInstallKind);
    } else if (obj.value(QStringLiteral("needsOnlineFix")).toBool()) {
        entry.installKind = InstallKind::BundledFix;
    }

    if (entry.id.isEmpty() && !entry.steamAppId.isEmpty())
        entry.id = QStringLiteral("steam-%1").arg(entry.steamAppId);
    if (entry.id.isEmpty())
        entry.id = slugifyCatalogId(entry.title, sourceId);

    // Plugin catalog JSON (arachnel.plugin.catalog.v1) also uses "entries" and carries
    // torrent magnets in uris[]. Ryuu/steamidra rows simply omit them.
    entry.sourcePageUrl = obj.value(QStringLiteral("articleUrl")).toString();
    if (entry.sourcePageUrl.isEmpty())
        entry.sourcePageUrl = obj.value(QStringLiteral("sourcePageUrl")).toString();
    const QJsonArray uris = obj.value(QStringLiteral("uris")).toArray();
    for (const QJsonValue& uri : uris) {
        const QString value = uri.toString().trimmed();
        if (!value.isEmpty())
            entry.magnetUris.append(value);
    }

    const QJsonArray addons = obj.value(QStringLiteral("addons")).toArray();
    entry.addons.reserve(addons.size());
    for (const QJsonValue& addonValue : addons) {
        if (!addonValue.isObject())
            continue;
        entry.addons.append(parseComponent(addonValue.toObject(), sourceId, entry.id));
    }
    // Keep catalog id-light: do not expand relay `dlc[]` into addons here (tens of MB × N).
    // Picker loads titles/covers via GET /v1/app/{id}/dlcs when install starts.
    return entry;
}

QString normalizeMagnetBtih(QString btih)
{
    btih = btih.trimmed();
    if (btih.size() == 40)
        return btih.toLower();

    if (btih.size() != 32)
        return btih.toLower();

    static const char* alphabet = "abcdefghijklmnopqrstuvwxyz234567";
    QByteArray out;
    out.reserve(20);

    quint32 buffer = 0;
    int bits = 0;
    for (const QChar ch : btih.toLower()) {
        const char* pos = std::strchr(alphabet, ch.toLatin1());
        if (!pos)
            return {};
        buffer = (buffer << 5) | static_cast<quint32>(pos - alphabet);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.append(static_cast<char>((buffer >> bits) & 0xff));
        }
    }

    if (out.size() != 20)
        return {};

    return QString::fromLatin1(out.toHex());
}

QString magnetBtih(const QStringList& uris)
{
    static const QRegularExpression pattern(
        QStringLiteral(R"(btih:([a-fA-F0-9]{40}|[A-Z2-7]{32}))"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QString& uri : uris) {
        const QRegularExpressionMatch match = pattern.match(uri);
        if (match.hasMatch())
            return normalizeMagnetBtih(match.captured(1));
    }
    return {};
}

void mergeAddons(QVector<CatalogComponent>& target, const QVector<CatalogComponent>& extra)
{
    QSet<QString> seen;
    for (const CatalogComponent& addon : target)
        seen.insert(addon.id);

    for (const CatalogComponent& addon : extra) {
        if (seen.contains(addon.id))
            continue;
        target.append(addon);
        seen.insert(addon.id);
    }
}

bool uploadDateIsNewer(const QString& candidate, const QString& existing)
{
    if (existing.isEmpty())
        return !candidate.isEmpty();
    if (candidate.isEmpty())
        return false;
    return candidate > existing;
}

void disambiguateDuplicateIds(QVector<CatalogEntry>& entries)
{
    QHash<QString, int> idCounts;
    for (const CatalogEntry& entry : entries)
        ++idCounts[entry.id];

    for (CatalogEntry& entry : entries) {
        if (idCounts.value(entry.id) <= 1)
            continue;

        const QString btih = magnetBtih(entry.magnetUris);
        if (!btih.isEmpty())
            entry.id += QLatin1Char('-') + btih.left(8);
        else if (!entry.uploadDate.isEmpty())
            entry.id += QLatin1Char('-') + entry.uploadDate.left(10).remove(QLatin1Char('-'));
    }
}

void deduplicateCatalogEntriesImpl(QVector<CatalogEntry>& entries)
{
    // Compact in place: a second vector of ~125k CatalogEntry (68 MB) used to coexist with the
    // first one at the peak of every catalog load.
    QHash<QString, int> keyToIndex;
    keyToIndex.reserve(entries.size());
    int write = 0;

    for (int read = 0; read < entries.size(); ++read) {
        CatalogEntry& entry = entries[read];
        const QString btih = magnetBtih(entry.magnetUris);
        const QString key = btih.isEmpty() ? entry.id : entry.id + QLatin1Char(':') + btih;

        const auto it = keyToIndex.constFind(key);
        if (it == keyToIndex.constEnd()) {
            keyToIndex.insert(key, write);
            if (write != read)
                entries[write] = std::move(entry);
            ++write;
            continue;
        }

        CatalogEntry& existing = entries[it.value()];
        if (uploadDateIsNewer(entry.uploadDate, existing.uploadDate)) {
            mergeAddons(entry.addons, existing.addons);
            existing = std::move(entry);
        } else {
            mergeAddons(existing.addons, entry.addons);
        }
    }

    entries.resize(write);
    disambiguateDuplicateIds(entries);
}

void attachOrphanAddons(QVector<CatalogEntry>& entries)
{
    QHash<QString, int> titleToIndex;
    for (int i = 0; i < entries.size(); ++i)
        titleToIndex.insert(entries.at(i).title, i);

    QVector<int> absorbed;
    for (int i = 0; i < entries.size(); ++i) {
        CatalogEntry& entry = entries[i];
        if (entry.itemKind == CatalogItemKind::Game || entry.parentEntryId.isEmpty())
            continue;

        const int parentIndex = titleToIndex.value(entry.parentEntryId, -1);
        if (parentIndex < 0 || parentIndex == i)
            continue;

        CatalogComponent component;
        component.id = entry.id;
        component.title = entry.title;
        component.fileSize = entry.sizeLabel;
        component.uploadDate = entry.uploadDate;
        component.kind = entry.itemKind;
        component.magnetUris = entry.magnetUris;
        entries[parentIndex].addons.append(component);
        absorbed.append(i);
    }

    for (int i = absorbed.size() - 1; i >= 0; --i)
        entries.removeAt(absorbed.at(i));
}

} // namespace

void deduplicateCatalogEntries(QVector<CatalogEntry>& entries)
{
    deduplicateCatalogEntriesImpl(entries);
}

QVector<CatalogEntry> parseCatalogFeed(const QByteArray& payload, const QString& sourceId)
{
    QVector<CatalogEntry> entries;
    enum class FeedKind { Hydra, Ryuu } kind = FeedKind::Ryuu;

    // The QJsonDocument of a 70 MB feed is itself ~70 MB: keep it scoped so it is released
    // before dedupe/post-processing instead of living until the function returns.
    {
        const QJsonDocument document = QJsonDocument::fromJson(payload);
        if (!document.isObject())
            return {};

        const QJsonObject root = document.object();

        // Hydra-compatible games.json
        const QJsonArray downloads = root.value(QStringLiteral("downloads")).toArray();
        if (!downloads.isEmpty()) {
            kind = FeedKind::Hydra;
            entries.reserve(downloads.size());
            for (const QJsonValue& value : downloads) {
                if (!value.isObject())
                    continue;
                entries.append(parseDownloadObject(value.toObject(), sourceId));
            }
        } else {
            // Arachnel Ryuu relay / steamidra catalog ({ "entries": [ ... ] }).
            QJsonArray ryuu = root.value(QStringLiteral("entries")).toArray();
            if (ryuu.isEmpty())
                ryuu = root.value(QStringLiteral("games")).toArray();
            if (ryuu.isEmpty())
                return {};

            QSet<QString> referencedDlc;
            const auto addDlcId = [&referencedDlc](QString id) {
                id = id.trimmed();
                if (id.startsWith(QStringLiteral("steam-")))
                    id = id.mid(6);
                if (!id.isEmpty())
                    referencedDlc.insert(id);
            };
            for (const QJsonValue& value : ryuu) {
                if (!value.isObject())
                    continue;
                const QJsonValue dlcVal = value.toObject().value(QStringLiteral("dlc"));
                if (dlcVal.isArray()) {
                    for (const QJsonValue& d : dlcVal.toArray()) {
                        if (d.isString())
                            addDlcId(d.toString());
                        else if (d.isDouble())
                            addDlcId(QString::number(d.toInteger()));
                    }
                } else if (dlcVal.isString()) {
                    for (const QString& part : dlcVal.toString().split(QLatin1Char(',')))
                        addDlcId(part);
                }
            }

            entries.reserve(ryuu.size());
            for (const QJsonValue& value : ryuu) {
                if (!value.isObject())
                    continue;
                CatalogEntry entry = parseRyuuEntryObject(value.toObject(), sourceId);
                if (!entry.steamAppId.isEmpty() && referencedDlc.contains(entry.steamAppId))
                    continue;
                entries.append(std::move(entry));
            }
        }
    }

    if (kind == FeedKind::Hydra) {
        attachOrphanAddons(entries);
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [](const CatalogEntry& entry) {
                                         return entry.itemKind != CatalogItemKind::Game;
                                     }),
                      entries.end());
    }
    deduplicateCatalogEntriesImpl(entries);
    return entries;
}

QString catalogFeedValidationError(const QByteArray& payload)
{
    const QByteArray trimmed = payload.trimmed();
    if (trimmed.isEmpty())
        return QCoreApplication::translate("Core", "Empty server response");

    if (trimmed.startsWith('<')) {
        const QByteArray lower = trimmed.toLower();
        if (lower.contains("<!doctype") || lower.contains("<html"))
            return QStringLiteral(
                "Сервер вернул HTML вместо JSON (часто Cloudflare). Попробуйте другое зеркало или URL.");
    }

    const QJsonDocument document = QJsonDocument::fromJson(payload);
    if (!document.isObject())
        return QCoreApplication::translate("Core", "Invalid JSON");

    const QJsonObject root = document.object();
    const bool hydra = root.contains(QStringLiteral("downloads"));
    const bool ryuu = root.contains(QStringLiteral("entries")) || root.contains(QStringLiteral("games"))
        || root.value(QStringLiteral("catalogKind")).toString().contains(QStringLiteral("ryuu"),
                                                                         Qt::CaseInsensitive);
    if (!hydra && !ryuu)
        return QCoreApplication::translate("Core", "No downloads array - not a Hydra catalog");

    if (hydra) {
        const QJsonArray downloads = root.value(QStringLiteral("downloads")).toArray();
        if (downloads.isEmpty())
            return QCoreApplication::translate("Core", "downloads array is empty");
    } else {
        QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
        if (entries.isEmpty())
            entries = root.value(QStringLiteral("games")).toArray();
        if (entries.isEmpty())
            return QCoreApplication::translate("Core", "Catalog entries array is empty");
    }

    return {};
}

int catalogFeedQuickCount(const QByteArray& payload)
{
    const QJsonDocument document = QJsonDocument::fromJson(payload);
    if (!document.isObject())
        return -1;
    const QJsonObject root = document.object();
    const QJsonArray downloads = root.value(QStringLiteral("downloads")).toArray();
    if (!downloads.isEmpty())
        return downloads.size();
    QJsonArray ryuu = root.value(QStringLiteral("entries")).toArray();
    if (ryuu.isEmpty())
        ryuu = root.value(QStringLiteral("games")).toArray();
    if (!ryuu.isEmpty())
        return ryuu.size();
    return -1;
}

QString catalogMagnetInfoHash(const QString& magnetUri)
{
    if (magnetUri.isEmpty())
        return {};
    return magnetBtih({magnetUri});
}

QString catalogMagnetInfoHash(const QStringList& magnetUris)
{
    return magnetBtih(magnetUris);
}

} // namespace arachnel::core
