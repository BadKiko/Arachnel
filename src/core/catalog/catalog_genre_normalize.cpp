#include "catalog_genre_normalize.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

namespace arachnel::core {

namespace {

const QHash<QString, QString>& genreAliasMap()
{
    static const QHash<QString, QString> map = [] {
        QHash<QString, QString> m;
        const auto add = [&m](const QString& key, std::initializer_list<const char*> aliases) {
            for (const char* a : aliases)
                m.insert(QString::fromUtf8(a).toLower(), key);
            m.insert(key.toLower(), key);
        };
        add(QStringLiteral("Action"),
            {"action", "acción", "aksiyon", "azione", "action games", "экшен", "экшн"});
        add(QStringLiteral("Adventure"),
            {"adventure", "aventura", "aventure", "avventura", "action-adventure", "приключения"});
        add(QStringLiteral("RPG"),
            {"rpg", "role-playing", "role playing", "jrpg", "arpg", "action rpg", "crpg",
             "party-based rpg", "turn-based rpg", "dungeon crawler", "ролевые"});
        add(QStringLiteral("Strategy"),
            {"strategy", "estrategia", "stratégie", "strategia", "стратегии"});
        add(QStringLiteral("Simulation"),
            {"simulation", "simulación", "simulation games", "симуляторы", "simulator"});
        add(QStringLiteral("Sports"), {"sports", "deportes", "sport", "спорт"});
        add(QStringLiteral("Racing"), {"racing", "carreras", "course", "гонки", "driving", "automobile sim"});
        add(QStringLiteral("Indie"), {"indie", "инди"});
        add(QStringLiteral("Casual"), {"casual", "казуальные", "casual games"});
        add(QStringLiteral("Horror"), {"horror", "terror", "хоррор", "ужасы", "survival horror", "psychological horror",
             "cosmic horror"});
        add(QStringLiteral("Puzzle"), {"puzzle", "puzzles", "logic", "головоломки"});
        add(QStringLiteral("Shooter"),
            {"shooter", "fps", "tps", "шутер", "шутеры", "first-person shooter", "third-person shooter",
             "looter shooter", "hero shooter", "arena shooter", "tactical shooter",
             "top-down shooter"});
        add(QStringLiteral("Platformer"), {"platformer", "platform", "2d platformer", "3d platformer", "puzzle platformer",
             "precision platformer", "платформеры", "платформер"});
        add(QStringLiteral("Fighting"), {"fighting", "fight", "файтинги", "файтинг", "2d fighter", "3d fighter"});
        add(QStringLiteral("Survival"), {"survival", "open world survival craft", "выживание"});
        add(QStringLiteral("Open World"), {"open world", "открытый мир"});
        add(QStringLiteral("Visual Novel"), {"visual novel", "визуальная новелла"});
        add(QStringLiteral("Card"), {"card", "card game", "deckbuilding", "deckbuilder", "card battler", "trading card game",
             "карточные"});
        add(QStringLiteral("Roguelike"), {"roguelike", "roguelite", "action roguelike", "roguelike deckbuilder", "traditional roguelike",
             "рогалик", "рогалики"});
        add(QStringLiteral("Early Access"),
            {"early access", "acceso anticipado", "accès anticipé", "ранний доступ"});
        add(QStringLiteral("Free to Play"), {"free to play", "f2p", "бесплатные"});
        add(QStringLiteral("Massively Multiplayer"),
            {"massively multiplayer", "mmo", "mmorpg", "массовый мультиплеер"});
        add(QStringLiteral("VR"),
            {"vr", "virtual reality", "vr games", "vr only", "vr-only", "vr support", "vr supported",
             "valve index", "htc vive", "oculus", "виртуальная реальность", "поддержка vr",
             "только vr"});
        add(QStringLiteral("Metroidvania"),
            {"metroidvania", "метроидвания"});
        add(QStringLiteral("Souls-like"),
            {"souls-like", "soulslike", "souls like", "соулслайк"});
        add(QStringLiteral("Hack and Slash"),
            {"hack and slash", "hack & slash", "hack-and-slash", "hack'n'slash", "character action game", "слэшер"});
        add(QStringLiteral("Beat 'em Up"),
            {"beat 'em up", "beat em up", "beat'em up", "brawler"});
        add(QStringLiteral("Shoot 'em Up"),
            {"shoot 'em up", "shoot em up", "shmup", "bullet hell", "twin stick shooter"});
        add(QStringLiteral("Stealth"),
            {"stealth", "стелс"});
        add(QStringLiteral("Battle Royale"),
            {"battle royale", "королевская битва"});
        add(QStringLiteral("MOBA"),
            {"moba"});
        add(QStringLiteral("Rhythm"),
            {"rhythm", "rhythm game", "music", "ритм"});
        add(QStringLiteral("Party"),
            {"party", "party game", "minigames"});
        add(QStringLiteral("Tower Defense"),
            {"tower defense", "tower defence"});
        add(QStringLiteral("RTS"),
            {"rts", "real-time strategy", "real time strategy", "real-time tactics", "real time tactics", "стратегия в реальном времени"});
        add(QStringLiteral("Turn-Based"),
            {"turn-based", "turn based", "turn-based strategy", "turn-based tactics", "turn-based combat", "пошаговая стратегия", "пошаговые"});
        add(QStringLiteral("Tactical"),
            {"tactical", "tactics", "tactical rpg", "strategy rpg", "wargame", "тактика"});
        add(QStringLiteral("4X"),
            {"4x"});
        add(QStringLiteral("Grand Strategy"),
            {"grand strategy", "глобальная стратегия"});
        add(QStringLiteral("City Builder"),
            {"city builder", "city-builder", "citybuilder", "градостроительный симулятор"});
        add(QStringLiteral("Colony Sim"),
            {"colony sim", "colony simulator", "base building"});
        add(QStringLiteral("Management"),
            {"management", "business", "economy", "tycoon", "resource management",
             "time management", "менеджмент", "экономика"});
        add(QStringLiteral("Automation"),
            {"automation", "factory", "автоматизация"});
        add(QStringLiteral("Crafting"),
            {"crafting", "building", "крафтинг"});
        add(QStringLiteral("Sandbox"),
            {"sandbox", "песочница"});
        add(QStringLiteral("Farming Sim"),
            {"farming sim", "farming", "agriculture"});
        add(QStringLiteral("Life Sim"),
            {"life sim", "life simulation"});
        add(QStringLiteral("Dating Sim"),
            {"dating sim", "otome", "romance"});
        add(QStringLiteral("Point & Click"),
            {"point & click", "point and click", "point-and-click"});
        add(QStringLiteral("Walking Simulator"),
            {"walking simulator", "симулятор ходьбы"});
        add(QStringLiteral("Story Rich"),
            {"story rich", "interactive fiction", "choices matter", "multiple endings",
             "choose your own adventure", "сюжетная"});
        add(QStringLiteral("Mystery"),
            {"mystery", "detective", "investigation", "hidden object", "детектив"});
        add(QStringLiteral("Sci-fi"),
            {"sci-fi", "science fiction", "space", "space sim", "научная фантастика", "космос"});
        add(QStringLiteral("Fantasy"),
            {"fantasy", "dark fantasy", "фэнтези"});
        add(QStringLiteral("Post-apocalyptic"),
            {"post-apocalyptic", "post apocalyptic", "постапокалипсис"});
        add(QStringLiteral("Cyberpunk"),
            {"cyberpunk", "киберпанк"});
        add(QStringLiteral("Anime"),
            {"anime", "аниме"});
        add(QStringLiteral("Pixel Graphics"),
            {"pixel graphics", "pixel art", "пиксельная графика"});
        add(QStringLiteral("Cozy"),
            {"cozy", "cosy", "relaxing", "wholesome"});
        add(QStringLiteral("Arcade"),
            {"arcade", "аркады", "аркада"});
        add(QStringLiteral("Idle"),
            {"idle", "idler", "incremental", "clicker"});
        add(QStringLiteral("Zombies"),
            {"zombies", "zombie", "зомби"});
        add(QStringLiteral("Military"),
            {"military", "war", "world war ii", "world war i", "wwii", "война"});
        return m;
    }();
    return map;
}

} // namespace

QString canonicalizeGenreToken(const QString& rawToken)
{
    const QString trimmed = rawToken.trimmed();
    if (trimmed.isEmpty())
        return {};
    const QString lower = trimmed.toLower();
    const auto it = genreAliasMap().constFind(lower);
    if (it != genreAliasMap().cend())
        return it.value();
    return {};
}

QStringList canonicalizeGenreTokens(const QStringList& rawTokens)
{
    QStringList keys;
    QHash<QString, bool> seen;
    for (const QString& raw : rawTokens) {
        const QString key = canonicalizeGenreToken(raw);
        if (key.isEmpty() || seen.contains(key))
            continue;
        seen.insert(key, true);
        keys.append(key);
    }
    return keys;
}

QString genreKeyForSteamTagId(int tagId)
{
    // Steam store tag ids (store.steampowered.com/tagdata/populartags/english), same in every language.
    static const QHash<int, QString> map = {
        {9, QStringLiteral("Strategy")}, // Strategy
        {19, QStringLiteral("Action")}, // Action
        {21, QStringLiteral("Adventure")}, // Adventure
        {113, QStringLiteral("Free to Play")}, // Free to Play
        {122, QStringLiteral("RPG")}, // RPG
        {128, QStringLiteral("Massively Multiplayer")}, // Massively Multiplayer
        {492, QStringLiteral("Indie")}, // Indie
        {493, QStringLiteral("Early Access")}, // Early Access
        {597, QStringLiteral("Casual")}, // Casual
        {599, QStringLiteral("Simulation")}, // Simulation
        {699, QStringLiteral("Racing")}, // Racing
        {701, QStringLiteral("Sports")}, // Sports
        {1621, QStringLiteral("Rhythm")}, // Music
        {1625, QStringLiteral("Platformer")}, // Platformer
        {1628, QStringLiteral("Metroidvania")}, // Metroidvania
        {1643, QStringLiteral("Crafting")}, // Building
        {1644, QStringLiteral("Racing")}, // Driving
        {1645, QStringLiteral("Tower Defense")}, // Tower Defense
        {1646, QStringLiteral("Hack and Slash")}, // Hack and Slash
        {1654, QStringLiteral("Cozy")}, // Relaxing
        {1659, QStringLiteral("Zombies")}, // Zombies
        {1662, QStringLiteral("Survival")}, // Survival
        {1663, QStringLiteral("Shooter")}, // FPS
        {1664, QStringLiteral("Puzzle")}, // Puzzle
        {1666, QStringLiteral("Card")}, // Card Game
        {1667, QStringLiteral("Horror")}, // Horror
        {1670, QStringLiteral("4X")}, // 4X
        {1676, QStringLiteral("RTS")}, // RTS
        {1677, QStringLiteral("Turn-Based")}, // Turn-Based
        {1678, QStringLiteral("Military")}, // War
        {1684, QStringLiteral("Fantasy")}, // Fantasy
        {1687, QStringLiteral("Stealth")}, // Stealth
        {1695, QStringLiteral("Open World")}, // Open World
        {1698, QStringLiteral("Point & Click")}, // Point & Click
        {1702, QStringLiteral("Crafting")}, // Crafting
        {1708, QStringLiteral("Tactical")}, // Tactical
        {1716, QStringLiteral("Roguelike")}, // Roguelike
        {1718, QStringLiteral("MOBA")}, // MOBA
        {1720, QStringLiteral("RPG")}, // Dungeon Crawler
        {1721, QStringLiteral("Horror")}, // Psychological Horror
        {1738, QStringLiteral("Mystery")}, // Hidden Object
        {1741, QStringLiteral("Turn-Based")}, // Turn-Based Strategy
        {1742, QStringLiteral("Story Rich")}, // Story Rich
        {1743, QStringLiteral("Fighting")}, // Fighting
        {1752, QStringLiteral("Rhythm")}, // Rhythm
        {1754, QStringLiteral("Massively Multiplayer")}, // MMORPG
        {1755, QStringLiteral("Sci-fi")}, // Space
        {1773, QStringLiteral("Arcade")}, // Arcade
        {1774, QStringLiteral("Shooter")}, // Shooter
        {3799, QStringLiteral("Visual Novel")}, // Visual Novel
        {3810, QStringLiteral("Sandbox")}, // Sandbox
        {3813, QStringLiteral("RTS")}, // Real Time Tactics
        {3814, QStringLiteral("Shooter")}, // Third-Person Shooter
        {3835, QStringLiteral("Post-apocalyptic")}, // Post-apocalyptic
        {3877, QStringLiteral("Platformer")}, // Precision Platformer
        {3942, QStringLiteral("Sci-fi")}, // Sci-fi
        {3955, QStringLiteral("Hack and Slash")}, // Character Action Game
        {3959, QStringLiteral("Roguelike")}, // Roguelite
        {3964, QStringLiteral("Pixel Graphics")}, // Pixel Graphics
        {3978, QStringLiteral("Horror")}, // Survival Horror
        {4085, QStringLiteral("Anime")}, // Anime
        {4106, QStringLiteral("Adventure")}, // Action-Adventure
        {4115, QStringLiteral("Cyberpunk")}, // Cyberpunk
        {4150, QStringLiteral("Military")}, // World War II
        {4158, QStringLiteral("Beat 'em Up")}, // Beat 'em up
        {4168, QStringLiteral("Military")}, // Military
        {4231, QStringLiteral("RPG")}, // Action RPG
        {4255, QStringLiteral("Shoot 'em Up")}, // Shoot 'Em Up
        {4325, QStringLiteral("Turn-Based")}, // Turn-Based Combat
        {4328, QStringLiteral("City Builder")}, // City Builder
        {4364, QStringLiteral("Grand Strategy")}, // Grand Strategy
        {4434, QStringLiteral("RPG")}, // JRPG
        {4474, QStringLiteral("RPG")}, // CRPG
        {4486, QStringLiteral("Story Rich")}, // Choose Your Own Adventure
        {4520, QStringLiteral("Farming Sim")}, // Farming
        {4604, QStringLiteral("Fantasy")}, // Dark Fantasy
        {4637, QStringLiteral("Shooter")}, // Top-Down Shooter
        {4684, QStringLiteral("Tactical")}, // Wargame
        {4695, QStringLiteral("Management")}, // Economy
        {4736, QStringLiteral("Fighting")}, // 2D Fighter
        {4758, QStringLiteral("Shoot 'em Up")}, // Twin Stick Shooter
        {4885, QStringLiteral("Shoot 'em Up")}, // Bullet Hell
        {4947, QStringLiteral("Dating Sim")}, // Romance
        {5379, QStringLiteral("Platformer")}, // 2D Platformer
        {5382, QStringLiteral("Military")}, // World War I
        {5395, QStringLiteral("Platformer")}, // 3D Platformer
        {5537, QStringLiteral("Platformer")}, // Puzzle Platformer
        {5547, QStringLiteral("Shooter")}, // Arena Shooter
        {5613, QStringLiteral("Mystery")}, // Detective
        {5716, QStringLiteral("Mystery")}, // Mystery
        {5900, QStringLiteral("Walking Simulator")}, // Walking Simulator
        {6129, QStringLiteral("Puzzle")}, // Logic
        {6426, QStringLiteral("Story Rich")}, // Choices Matter
        {6506, QStringLiteral("Fighting")}, // 3D Fighter
        {6971, QStringLiteral("Story Rich")}, // Multiple Endings
        {7108, QStringLiteral("Party")}, // Party
        {7178, QStringLiteral("Party")}, // Party Game
        {7332, QStringLiteral("Colony Sim")}, // Base Building
        {8093, QStringLiteral("Party")}, // Minigames
        {8369, QStringLiteral("Mystery")}, // Investigation
        {8945, QStringLiteral("Management")}, // Resource Management
        {9271, QStringLiteral("Card")}, // Trading Card Game
        {9551, QStringLiteral("Dating Sim")}, // Dating Sim
        {10235, QStringLiteral("Life Sim")}, // Life Sim
        {10695, QStringLiteral("RPG")}, // Party-Based RPG
        {11014, QStringLiteral("Story Rich")}, // Interactive Fiction
        {12472, QStringLiteral("Management")}, // Management
        {14139, QStringLiteral("Turn-Based")}, // Turn-Based Tactics
        {16598, QStringLiteral("Sci-fi")}, // Space Sim
        {16689, QStringLiteral("Management")}, // Time Management
        {17305, QStringLiteral("Tactical")}, // Strategy RPG
        {21725, QStringLiteral("Tactical")}, // Tactical RPG
        {21978, QStringLiteral("VR")}, // VR
        {22602, QStringLiteral("Farming Sim")}, // Agriculture
        {29482, QStringLiteral("Souls-like")}, // Souls-like
        {31579, QStringLiteral("Dating Sim")}, // Otome
        {32322, QStringLiteral("Card")}, // Deckbuilding
        {42804, QStringLiteral("Roguelike")}, // Action Roguelike
        {87918, QStringLiteral("Farming Sim")}, // Farming Sim
        {97376, QStringLiteral("Cozy")}, // Cozy
        {176981, QStringLiteral("Battle Royale")}, // Battle Royale
        {220585, QStringLiteral("Colony Sim")}, // Colony Sim
        {255534, QStringLiteral("Automation")}, // Automation
        {353880, QStringLiteral("Shooter")}, // Looter Shooter
        {454187, QStringLiteral("Roguelike")}, // Traditional Roguelike
        {552282, QStringLiteral("Cozy")}, // Wholesome
        {560542, QStringLiteral("Idle")}, // Incremental
        {615955, QStringLiteral("Idle")}, // Idler
        {620519, QStringLiteral("Shooter")}, // Hero Shooter
        {791774, QStringLiteral("Card")}, // Card Battler
        {1091588, QStringLiteral("Roguelike")}, // Roguelike Deckbuilder
        {1100687, QStringLiteral("Racing")}, // Automobile Sim
        {1100689, QStringLiteral("Survival")}, // Open World Survival Craft
    };
    return map.value(tagId);
}

int steamTagIdForGenreKey(const QString& canonicalKey)
{
    // Steam tag that stands for a curated genre (exact name first, else the most popular alias).
    static const QHash<QString, int> map = {
        {QStringLiteral("Strategy"), 9}, // Strategy
        {QStringLiteral("Action"), 19}, // Action
        {QStringLiteral("Adventure"), 21}, // Adventure
        {QStringLiteral("Free to Play"), 113}, // Free to Play
        {QStringLiteral("RPG"), 122}, // RPG
        {QStringLiteral("Massively Multiplayer"), 128}, // Massively Multiplayer
        {QStringLiteral("Indie"), 492}, // Indie
        {QStringLiteral("Early Access"), 493}, // Early Access
        {QStringLiteral("Casual"), 597}, // Casual
        {QStringLiteral("Simulation"), 599}, // Simulation
        {QStringLiteral("Racing"), 699}, // Racing
        {QStringLiteral("Sports"), 701}, // Sports
        {QStringLiteral("Platformer"), 1625}, // Platformer
        {QStringLiteral("Metroidvania"), 1628}, // Metroidvania
        {QStringLiteral("Tower Defense"), 1645}, // Tower Defense
        {QStringLiteral("Hack and Slash"), 1646}, // Hack and Slash
        {QStringLiteral("Zombies"), 1659}, // Zombies
        {QStringLiteral("Survival"), 1662}, // Survival
        {QStringLiteral("Puzzle"), 1664}, // Puzzle
        {QStringLiteral("Card"), 1666}, // Card Game
        {QStringLiteral("Horror"), 1667}, // Horror
        {QStringLiteral("4X"), 1670}, // 4X
        {QStringLiteral("RTS"), 1676}, // RTS
        {QStringLiteral("Turn-Based"), 1677}, // Turn-Based
        {QStringLiteral("Fantasy"), 1684}, // Fantasy
        {QStringLiteral("Stealth"), 1687}, // Stealth
        {QStringLiteral("Open World"), 1695}, // Open World
        {QStringLiteral("Point & Click"), 1698}, // Point & Click
        {QStringLiteral("Crafting"), 1702}, // Crafting
        {QStringLiteral("Tactical"), 1708}, // Tactical
        {QStringLiteral("Roguelike"), 1716}, // Roguelike
        {QStringLiteral("MOBA"), 1718}, // MOBA
        {QStringLiteral("Story Rich"), 1742}, // Story Rich
        {QStringLiteral("Fighting"), 1743}, // Fighting
        {QStringLiteral("Rhythm"), 1752}, // Rhythm
        {QStringLiteral("Arcade"), 1773}, // Arcade
        {QStringLiteral("Shooter"), 1774}, // Shooter
        {QStringLiteral("Visual Novel"), 3799}, // Visual Novel
        {QStringLiteral("Sandbox"), 3810}, // Sandbox
        {QStringLiteral("Post-apocalyptic"), 3835}, // Post-apocalyptic
        {QStringLiteral("Sci-fi"), 3942}, // Sci-fi
        {QStringLiteral("Pixel Graphics"), 3964}, // Pixel Graphics
        {QStringLiteral("Anime"), 4085}, // Anime
        {QStringLiteral("Cyberpunk"), 4115}, // Cyberpunk
        {QStringLiteral("Beat 'em Up"), 4158}, // Beat 'em up
        {QStringLiteral("Military"), 4168}, // Military
        {QStringLiteral("Shoot 'em Up"), 4255}, // Shoot 'Em Up
        {QStringLiteral("City Builder"), 4328}, // City Builder
        {QStringLiteral("Grand Strategy"), 4364}, // Grand Strategy
        {QStringLiteral("Mystery"), 5716}, // Mystery
        {QStringLiteral("Walking Simulator"), 5900}, // Walking Simulator
        {QStringLiteral("Party"), 7108}, // Party
        {QStringLiteral("Dating Sim"), 9551}, // Dating Sim
        {QStringLiteral("Life Sim"), 10235}, // Life Sim
        {QStringLiteral("Management"), 12472}, // Management
        {QStringLiteral("VR"), 21978}, // VR
        {QStringLiteral("Souls-like"), 29482}, // Souls-like
        {QStringLiteral("Farming Sim"), 87918}, // Farming Sim
        {QStringLiteral("Cozy"), 97376}, // Cozy
        {QStringLiteral("Battle Royale"), 176981}, // Battle Royale
        {QStringLiteral("Colony Sim"), 220585}, // Colony Sim
        {QStringLiteral("Automation"), 255534}, // Automation
        {QStringLiteral("Idle"), 560542}, // Incremental
    };
    return map.value(canonicalKey, 0);
}

const QStringList& curatedGenreKeys()
{
    static const QStringList keys = {
        QStringLiteral("Action"),
        QStringLiteral("Adventure"),
        QStringLiteral("RPG"),
        QStringLiteral("Strategy"),
        QStringLiteral("Simulation"),
        QStringLiteral("Shooter"),
        QStringLiteral("Horror"),
        QStringLiteral("Indie"),
        QStringLiteral("Casual"),
        QStringLiteral("Sports"),
        QStringLiteral("Racing"),
        QStringLiteral("Puzzle"),
        QStringLiteral("Platformer"),
        QStringLiteral("Fighting"),
        QStringLiteral("Survival"),
        QStringLiteral("Open World"),
        QStringLiteral("Roguelike"),
        QStringLiteral("Visual Novel"),
        QStringLiteral("Card"),
        QStringLiteral("Early Access"),
        QStringLiteral("Free to Play"),
        QStringLiteral("Massively Multiplayer"),
        QStringLiteral("VR"),
        QStringLiteral("Metroidvania"),
        QStringLiteral("Souls-like"),
        QStringLiteral("Hack and Slash"),
        QStringLiteral("Beat 'em Up"),
        QStringLiteral("Shoot 'em Up"),
        QStringLiteral("Stealth"),
        QStringLiteral("Battle Royale"),
        QStringLiteral("MOBA"),
        QStringLiteral("Rhythm"),
        QStringLiteral("Party"),
        QStringLiteral("Tower Defense"),
        QStringLiteral("RTS"),
        QStringLiteral("Turn-Based"),
        QStringLiteral("Tactical"),
        QStringLiteral("4X"),
        QStringLiteral("Grand Strategy"),
        QStringLiteral("City Builder"),
        QStringLiteral("Colony Sim"),
        QStringLiteral("Management"),
        QStringLiteral("Automation"),
        QStringLiteral("Crafting"),
        QStringLiteral("Sandbox"),
        QStringLiteral("Farming Sim"),
        QStringLiteral("Life Sim"),
        QStringLiteral("Dating Sim"),
        QStringLiteral("Point & Click"),
        QStringLiteral("Walking Simulator"),
        QStringLiteral("Story Rich"),
        QStringLiteral("Mystery"),
        QStringLiteral("Sci-fi"),
        QStringLiteral("Fantasy"),
        QStringLiteral("Post-apocalyptic"),
        QStringLiteral("Cyberpunk"),
        QStringLiteral("Anime"),
        QStringLiteral("Pixel Graphics"),
        QStringLiteral("Cozy"),
        QStringLiteral("Arcade"),
        QStringLiteral("Idle"),
        QStringLiteral("Zombies"),
        QStringLiteral("Military"),
    };
    return keys;
}

int curatedGenreBitIndex(const QString& canonicalKey)
{
    if (canonicalKey.isEmpty())
        return -1;
    static const QHash<QString, int> index = [] {
        QHash<QString, int> m;
        const QStringList& keys = curatedGenreKeys();
        m.reserve(keys.size());
        for (int i = 0; i < keys.size(); ++i)
            m.insert(keys.at(i), i);
        return m;
    }();
    return index.value(canonicalKey, -1);
}

quint64 curatedGenreBit(const QString& canonicalKey)
{
    const int idx = curatedGenreBitIndex(canonicalKey);
    if (idx < 0 || idx >= 64)
        return 0;
    return quint64(1) << idx;
}

quint64 genreBitsFromTokens(const QStringList& rawTokens)
{
    // Same few hundred tags across the whole catalog: canonicalize each distinct token once
    // per thread (-1 = not a curated genre).
    thread_local QHash<QString, int> cache;
    constexpr int kMaxCached = 8192;
    quint64 bits = 0;
    for (const QString& raw : rawTokens) {
        int idx;
        const auto it = cache.constFind(raw);
        if (it != cache.cend()) {
            idx = it.value();
        } else {
            idx = curatedGenreBitIndex(canonicalizeGenreToken(raw));
            if (cache.size() < kMaxCached)
                cache.insert(raw, idx);
        }
        if (idx >= 0)
            bits |= (quint64(1) << idx);
    }
    return bits;
}

QStringList curatedGenreKeysFromBits(quint64 bits)
{
    QStringList keys;
    const QStringList& all = curatedGenreKeys();
    keys.reserve(all.size());
    for (int i = 0; i < all.size(); ++i) {
        if (bits & (quint64(1) << i))
            keys.append(all.at(i));
    }
    return keys;
}

QString genreLabelsFromBits(quint64 bits)
{
    // Steam's coarse store genres go last: cards and details show only the first few labels,
    // and "Metroidvania, Souls-like" says more than "Action, Adventure, Indie".
    static const QSet<QString> broad = {
        QStringLiteral("Action"),       QStringLiteral("Adventure"),
        QStringLiteral("Indie"),        QStringLiteral("Casual"),
        QStringLiteral("Simulation"),   QStringLiteral("Strategy"),
        QStringLiteral("RPG"),          QStringLiteral("Sports"),
        QStringLiteral("Racing"),       QStringLiteral("Early Access"),
        QStringLiteral("Free to Play"), QStringLiteral("Massively Multiplayer"),
    };
    QStringList specific;
    QStringList general;
    const QStringList& keys = curatedGenreKeys();
    for (int i = 0; i < keys.size(); ++i) {
        if (bits & (quint64(1) << i))
            (broad.contains(keys.at(i)) ? general : specific).append(genreDisplayLabel(keys.at(i)));
    }
    return (specific + general).join(QLatin1String(", "));
}

QString genreDisplayLabel(const QString& canonicalKey)
{
    if (canonicalKey.isEmpty())
        return {};
    static const QHash<QString, const char*> trKeys = {
        {QStringLiteral("Action"), QT_TRANSLATE_NOOP("Core", "Action")},
        {QStringLiteral("Adventure"), QT_TRANSLATE_NOOP("Core", "Adventure")},
        {QStringLiteral("RPG"), QT_TRANSLATE_NOOP("Core", "RPG")},
        {QStringLiteral("Strategy"), QT_TRANSLATE_NOOP("Core", "Strategy")},
        {QStringLiteral("Simulation"), QT_TRANSLATE_NOOP("Core", "Simulation")},
        {QStringLiteral("Sports"), QT_TRANSLATE_NOOP("Core", "Sports")},
        {QStringLiteral("Racing"), QT_TRANSLATE_NOOP("Core", "Racing")},
        {QStringLiteral("Indie"), QT_TRANSLATE_NOOP("Core", "Indie")},
        {QStringLiteral("Casual"), QT_TRANSLATE_NOOP("Core", "Casual")},
        {QStringLiteral("Horror"), QT_TRANSLATE_NOOP("Core", "Horror")},
        {QStringLiteral("Puzzle"), QT_TRANSLATE_NOOP("Core", "Puzzle")},
        {QStringLiteral("Shooter"), QT_TRANSLATE_NOOP("Core", "Shooter")},
        {QStringLiteral("Platformer"), QT_TRANSLATE_NOOP("Core", "Platformer")},
        {QStringLiteral("Fighting"), QT_TRANSLATE_NOOP("Core", "Fighting")},
        {QStringLiteral("Survival"), QT_TRANSLATE_NOOP("Core", "Survival")},
        {QStringLiteral("Open World"), QT_TRANSLATE_NOOP("Core", "Open World")},
        {QStringLiteral("Visual Novel"), QT_TRANSLATE_NOOP("Core", "Visual Novel")},
        {QStringLiteral("Card"), QT_TRANSLATE_NOOP("Core", "Card")},
        {QStringLiteral("Roguelike"), QT_TRANSLATE_NOOP("Core", "Roguelike")},
        {QStringLiteral("Early Access"), QT_TRANSLATE_NOOP("Core", "Early Access")},
        {QStringLiteral("Free to Play"), QT_TRANSLATE_NOOP("Core", "Free to Play")},
        {QStringLiteral("Massively Multiplayer"),
         QT_TRANSLATE_NOOP("Core", "Massively Multiplayer")},
        {QStringLiteral("VR"), QT_TRANSLATE_NOOP("Core", "VR")},
        {QStringLiteral("Metroidvania"), QT_TRANSLATE_NOOP("Core", "Metroidvania")},
        {QStringLiteral("Souls-like"), QT_TRANSLATE_NOOP("Core", "Souls-like")},
        {QStringLiteral("Hack and Slash"), QT_TRANSLATE_NOOP("Core", "Hack and Slash")},
        {QStringLiteral("Beat 'em Up"), QT_TRANSLATE_NOOP("Core", "Beat 'em Up")},
        {QStringLiteral("Shoot 'em Up"), QT_TRANSLATE_NOOP("Core", "Shoot 'em Up")},
        {QStringLiteral("Stealth"), QT_TRANSLATE_NOOP("Core", "Stealth")},
        {QStringLiteral("Battle Royale"), QT_TRANSLATE_NOOP("Core", "Battle Royale")},
        {QStringLiteral("MOBA"), QT_TRANSLATE_NOOP("Core", "MOBA")},
        {QStringLiteral("Rhythm"), QT_TRANSLATE_NOOP("Core", "Rhythm")},
        {QStringLiteral("Party"), QT_TRANSLATE_NOOP("Core", "Party")},
        {QStringLiteral("Tower Defense"), QT_TRANSLATE_NOOP("Core", "Tower Defense")},
        {QStringLiteral("RTS"), QT_TRANSLATE_NOOP("Core", "RTS")},
        {QStringLiteral("Turn-Based"), QT_TRANSLATE_NOOP("Core", "Turn-Based")},
        {QStringLiteral("Tactical"), QT_TRANSLATE_NOOP("Core", "Tactical")},
        {QStringLiteral("4X"), QT_TRANSLATE_NOOP("Core", "4X")},
        {QStringLiteral("Grand Strategy"), QT_TRANSLATE_NOOP("Core", "Grand Strategy")},
        {QStringLiteral("City Builder"), QT_TRANSLATE_NOOP("Core", "City Builder")},
        {QStringLiteral("Colony Sim"), QT_TRANSLATE_NOOP("Core", "Colony Sim")},
        {QStringLiteral("Management"), QT_TRANSLATE_NOOP("Core", "Management")},
        {QStringLiteral("Automation"), QT_TRANSLATE_NOOP("Core", "Automation")},
        {QStringLiteral("Crafting"), QT_TRANSLATE_NOOP("Core", "Crafting")},
        {QStringLiteral("Sandbox"), QT_TRANSLATE_NOOP("Core", "Sandbox")},
        {QStringLiteral("Farming Sim"), QT_TRANSLATE_NOOP("Core", "Farming Sim")},
        {QStringLiteral("Life Sim"), QT_TRANSLATE_NOOP("Core", "Life Sim")},
        {QStringLiteral("Dating Sim"), QT_TRANSLATE_NOOP("Core", "Dating Sim")},
        {QStringLiteral("Point & Click"), QT_TRANSLATE_NOOP("Core", "Point & Click")},
        {QStringLiteral("Walking Simulator"), QT_TRANSLATE_NOOP("Core", "Walking Simulator")},
        {QStringLiteral("Story Rich"), QT_TRANSLATE_NOOP("Core", "Story Rich")},
        {QStringLiteral("Mystery"), QT_TRANSLATE_NOOP("Core", "Mystery")},
        {QStringLiteral("Sci-fi"), QT_TRANSLATE_NOOP("Core", "Sci-fi")},
        {QStringLiteral("Fantasy"), QT_TRANSLATE_NOOP("Core", "Fantasy")},
        {QStringLiteral("Post-apocalyptic"), QT_TRANSLATE_NOOP("Core", "Post-apocalyptic")},
        {QStringLiteral("Cyberpunk"), QT_TRANSLATE_NOOP("Core", "Cyberpunk")},
        {QStringLiteral("Anime"), QT_TRANSLATE_NOOP("Core", "Anime")},
        {QStringLiteral("Pixel Graphics"), QT_TRANSLATE_NOOP("Core", "Pixel Graphics")},
        {QStringLiteral("Cozy"), QT_TRANSLATE_NOOP("Core", "Cozy")},
        {QStringLiteral("Arcade"), QT_TRANSLATE_NOOP("Core", "Arcade")},
        {QStringLiteral("Idle"), QT_TRANSLATE_NOOP("Core", "Idle")},
        {QStringLiteral("Zombies"), QT_TRANSLATE_NOOP("Core", "Zombies")},
        {QStringLiteral("Military"), QT_TRANSLATE_NOOP("Core", "Military")},
    };
    const auto it = trKeys.constFind(canonicalKey);
    if (it != trKeys.cend())
        return QCoreApplication::translate("Core", it.value());
    return canonicalKey;
}

} // namespace arachnel::core
