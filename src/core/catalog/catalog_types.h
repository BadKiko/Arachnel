#pragma once

#include "install_kind.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace arachnel::core {

enum class CatalogItemKind {
    Game = 0,
    Dlc,
    Addon,
};

enum class ComponentDelivery {
    Magnet = 0,
    Direct,
};

QString componentDeliveryLabel(ComponentDelivery delivery);

struct CatalogComponent {
    QString id;
    QString title;
    QStringList magnetUris;
    QString downloadUrl;
    QString referer;
    QString getfileUrl;
    QString fileSize;
    QString uploadDate;
    /** Store header / capsule art for the DLC picker. */
    QString coverUrl;
    /** Store screenshots (full-size URLs) for the DLC picker. */
    QStringList screenshotUrls;
    CatalogItemKind kind = CatalogItemKind::Dlc;
    ComponentDelivery delivery = ComponentDelivery::Magnet;
    bool optional = false;
    /** False when the source has no content/manifest for this DLC yet. */
    bool contentAvailable = true;
};

/** True for Store DLC ids only: `steam-{digits}`. Rejects `steam-227300-fix-….zip` junk. */
inline bool isSteamStoreDlcId(const QString& id)
{
    if (!id.startsWith(QLatin1String("steam-")))
        return false;
    const QString appId = id.mid(6);
    if (appId.isEmpty())
        return false;
    bool ok = false;
    appId.toLongLong(&ok);
    return ok;
}

struct CatalogEntry {
    QString id;
    QString title;
    /** Display path only (`file:` after CatalogCoverCoordinator). */
    QString coverUrl;
    /** Catalog/relay HTTPS cover hint. Tried before Steam metadata/CDN. */
    QString remoteCoverUrl;
    QString sourceId;
    QString sourcePageUrl;
    QString version;
    QString sizeLabel;
    QString description;
    QString genres;
    QString steamAppId;
    QString trailerUrl;
    QString trailerThumbnailUrl;
    QStringList screenshotUrls;
    InstallKind installKind = InstallKind::PortableArchive;
    QStringList magnetUris;
    QString uploadDate;
    QString parentEntryId;
    CatalogItemKind itemKind = CatalogItemKind::Game;
    QVector<CatalogComponent> addons;
    bool metadataPending = false;
    /** Steam Workshop support (store category 30); from relay catalog when known. */
    bool hasWorkshop = false;
    /** Genre bits 48-63; see catalogEntryGenreBits. */
    quint16 genreBitsTop = 0;
    /** Relay `dlcCount` / `dlc[]` length. Full DLC rows load on demand via /dlcs. */
    int dlcCount = 0;

    // Precomputed for filter/sort hot paths (filled by prepareCatalogEntry).
    QString titleLower;
    qint64 sizeBytes = 0;
    qint64 uploadDay = 0; // Julian day; 0 if unknown
    /** Curated genre bits 0-31 (see curatedGenreKeys). Unmapped locale tags are dropped. */
    quint32 genreBits = 0;
    /** Bitmask: Single=1, Co-op=2, Multiplayer=4 (from Steam categories / genres). */
    quint8 playModeMask = 0;
    /** Ryuu/DRM token - not a genre bit. */
    bool hasDrm = false;
    /** Genre bits 32-47; see catalogEntryGenreBits. */
    quint16 genreBitsMid = 0;

    // Steam-enrichment discovery signals (any catalog source; keyed by steamAppId).
    int recommendationsTotal = 0;
    int metacriticScore = 0; // 0 = unknown
    qint64 releaseDay = 0; // Julian day; 0 if unknown
    int currentPlayers = -1; // -1 = unknown / not fetched
    // SteamDB-style rating x100 (0-10000, 0 = no reviews); in former padding (plugin layout unchanged).
    quint16 reviewRating = 0;
    qint64 playersFetchedAt = 0; // unix secs
    double hypeScore = 0.0;
};

// Plugins share CatalogEntry's layout (plugin_api.h): the high genre bits live in what was
// alignment padding, so sizeof and every field offset stay as before.
inline quint64 catalogEntryGenreBits(const CatalogEntry& e)
{
    return quint64(e.genreBits) | (quint64(e.genreBitsMid) << 32) | (quint64(e.genreBitsTop) << 48);
}

inline void setCatalogEntryGenreBits(CatalogEntry& e, quint64 bits)
{
    e.genreBits = quint32(bits);
    e.genreBitsMid = quint16(bits >> 32);
    e.genreBitsTop = quint16(bits >> 48);
}

constexpr quint8 kPlayModeSingle = 1;
constexpr quint8 kPlayModeCoop = 2;
constexpr quint8 kPlayModeMulti = 4;
constexpr quint8 kPlayModeTogether = kPlayModeCoop | kPlayModeMulti;

constexpr quint8 kFilterFlagGame = 0x01;
constexpr quint8 kFilterFlagHasAddons = 0x02;

/** Tight row for the 100k filter worker (filled at merge, not from CatalogEntry). */
struct CatalogFilterRow {
    quint64 genreBits = 0;
    quint32 steamAppId = 0; // 0 = none; matched against Steam tag sets
    qint64 sizeBytes = 0;
    qint32 uploadDay = 0;
    quint8 playModeMask = 0;
    quint8 sourceSlot = 0;
    quint8 installKind = 0;
    quint8 flags = 0;
};

inline CatalogFilterRow catalogFilterRowFromEntry(const CatalogEntry& entry, quint8 sourceSlot)
{
    CatalogFilterRow row;
    row.genreBits = catalogEntryGenreBits(entry);
    row.steamAppId = entry.steamAppId.toUInt();
    row.sizeBytes = entry.sizeBytes;
    row.uploadDay = static_cast<qint32>(entry.uploadDay);
    row.playModeMask = entry.playModeMask;
    row.sourceSlot = sourceSlot;
    row.installKind = static_cast<quint8>(entry.installKind);
    if (entry.itemKind == CatalogItemKind::Game)
        row.flags |= kFilterFlagGame;
    if (entry.dlcCount > 0 || !entry.addons.isEmpty())
        row.flags |= kFilterFlagHasAddons;
    return row;
}

/** Derive play-mode bits from genre/category tokens (+ online-fix installKind fallback). */
quint8 playModeMaskFromEntry(const QStringList& genreTokens, InstallKind installKind);
/** True when catalog lists an Online Fix / repair add-on (not plain BundledFix install kind). */
bool catalogEntryHasOnlineFixAddon(const CatalogEntry& entry);

QString catalogItemKindLabel(CatalogItemKind kind);
QString repairCatalogEntryId(const QString& entryId);
QString slugifyCatalogId(const QString& title, const QString& sourceId);

/** Parse FreeTP-style size labels ("2.71 GB", "512 MB") into bytes; 0 if unknown. */
qint64 parseSizeLabelBytes(const QString& label);

/** Format byte counts as "512 MB" / "67.5 GB" for catalog size chips. */
QString formatSizeLabelBytes(qint64 bytes);

/** Fill titleLower / sizeBytes / uploadDay / genreBits from primary fields. */
void prepareCatalogEntry(CatalogEntry& entry);

} // namespace arachnel::core
