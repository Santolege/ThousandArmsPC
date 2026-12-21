/*
 * Thousand Arms PC — 116 RetroAchievements Trophy System & In-Game Cheats
 * =======================================================================
 *  - Integrates all 116 official achievements (928 pts) from
 *    https://retroachievements.org/game/11372
 *  - Binds trophy unlock state + timestamps directly to the active Memory Card
 *    image file (`<memcard_path>.trophies.json`, e.g. `saves/card1.mcd.trophies.json`),
 *    reloading dynamically whenever the user switches `.mcd` cards in the Launcher
 *    or at runtime.
 *  - Evaluates live PS1 RAM triggers on VBlank and pushes localized in-game
 *    OSD notifications (`host_osd_push`) when a trophy unlocks.
 *  - Provides 8 live in-game Cheats configurable from the Launcher `Secrets`
 *    tab (`Ctrl+Shift+T`) and persisted in `cheats.toml`.
 */

#include "tapc_trophies_cheats.h"
#include "tapc_editor_mod.h"
#include "tapc_qol.h"
#include "tapc_ra.h"
#include "tapc_undub.h"
#ifdef __ANDROID__
#include "tapc_android_bridge.h"
#endif
#include "../../thousand-arms-recomp/recomp-ui-src/src/common/launcher_i18n.h"

#include "host_osd.h"
#include "memcard.h"
#include "mod_plugins.h"
#include "text_xlate.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shellapi.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace {

namespace fs = std::filesystem;

struct TrophySpec {
    int index;
    uint32_t ra_id;
    int points;
    const char* category;
    const char* title_en;
    const char* desc_en;
    const char* title_ru;
    const char* desc_ru;
    const char* title_uk;
    const char* desc_uk;
};

static const TrophySpec kTrophies[] = {
#include "tapc_trophies_data.inc"
};

static constexpr int kTrophyCount = static_cast<int>(sizeof(kTrophies) / sizeof(kTrophies[0]));

struct CheatSpec {
    const char* key;
    const char* title_en;
    const char* desc_en;
    const char* title_ru;
    const char* desc_ru;
    const char* title_uk;
    const char* desc_uk;
};

static const CheatSpec kCheats[] = {
    {"inf_hp_ep",
     "Infinite HP & EP", "Keeps HP and EP full for all party members in field and battle.",
     "Бесконечные HP и EP", "Поддерживает полные HP и EP у всех бойцов отряда в бою и на карте.",
     "Нескінченні HP та EP", "Підтримує повні HP та EP у всіх бійців загону в бою та на мапі."},
    {"max_gp",
     "Max Money (999,999 GP)", "Keeps party money at 999,999 GP.",
     "Максимум денег (999 999 GP)", "Поддерживает запас золота на уровне 999 999 GP.",
     "Максимум грошей (999 999 GP)", "Підтримує запас золота на рівні 999 999 GP."},
    {"max_coins",
     "Max Casino Coins (50,000)", "Sets mini-game and casino coins to 50,000.",
     "Максимум жетонов казино (50 000)", "Устанавливает 50 000 жетонов для мини-игр и казино.",
     "Максимум жетонів казино (50 000)", "Встановлює 50 000 жетонів для мініігор та казино."},
    {"max_forge_charisma",
     "Max Forging Lv.10 & Charisma", "Sets Spirit Blacksmith level to 10, Charisma to 99, and Elemental Power to 250.",
     "Макс. уровень ковки (10) и харизма", "Уровень кузнеца 10, харизма 99 и сила стихий 250.",
     "Макс. рівень кування (10) та харизма", "Рівень коваля 10, харизма 99 та сила стихій 250."},
    {"max_level_stats",
     "Max Level 99 & Stats", "Raises party members to Level 99 with 999 HP/EP and high ATK/DEF.",
     "Макс. уровень 99 и характеристики", "Повышает отряд до 99 уровня (999 HP/EP и высокие АТК/ЗАЩ).",
     "Макс. рівень 99 та характеристики", "Підвищує загін до 99 рівня (999 HP/EP та високі АТК/ЗАХ)."},
    {"all_spells",
     "Unlock All 56 Spells (Meis)", "Unlocks all 56 Elemental & Spirit spells for Meis.",
     "Открыть все 56 заклинаний Мейса", "Открывает все 56 заклинаний для Мейса.",
     "Відкрити всі 56 заклять Мейса", "Відкриває всі 56 заклять для Мейса."},
    {"max_intimacy",
     "Max Girl Intimacy (Lv.10)", "Raises intimacy to Level 10 for every girl Meis has met.",
     "Макс. симпатия девушек (ур. 10)", "Повышает симпатию всех встреченных девушек до 10-го уровня.",
     "Макс. симпатія дівчат (рів. 10)", "Підвищує симпатію всіх зустрінутих дівчат до 10-го рівня."},
    {"stock_consumables",
     "Consumable Items x50", "Stocks healing & battle consumables (Potions, Elixirs, Revives, Bottles) at 50.",
     "Расходные предметы x50", "Пополняет лечебные и боевые расходники (зелья, эликсиры и др.) до 50 шт.",
     "Витратні предмети x50", "Поповнює лікувальні та бойові витратники (зілля, еліксири тощо) до 50 шт."},
};

static constexpr int kCheatCount = static_cast<int>(sizeof(kCheats) / sizeof(kCheats[0]));

struct TrophyStateItem {
    bool unlocked = false;
    std::string date_str;
};

static std::mutex g_mtx;
static std::string g_active_mcd_path;
static std::string g_active_json_path;
static std::array<TrophyStateItem, kTrophyCount> g_state{};
static std::array<std::atomic<bool>, kCheatCount> g_cheat_enabled{};
static bool g_cheats_loaded = false;
static uint32_t g_tick_counter = 0;
static uint16_t g_prev_coins = 0;
static bool g_coins_seeded = false;

static fs::path resolve_app_dir() {
#ifdef __ANDROID__
    const char* abase = tapc_android_get_base_dir();
    if (abase && *abase) {
        return fs::path(abase);
    }
#endif
    const char* proj = text_xlate_project_root();
    std::error_code ec;
    if (proj && *proj && fs::is_directory(proj, ec)) {
        return fs::path(proj);
    }
    const char* base = SDL_GetBasePath();
    if (base && *base) {
        return fs::path(base);
    }
    return fs::current_path(ec);
}

static std::string format_now_timestamp() {
    std::time_t now = std::time(nullptr);
    std::tm tm_val{};
#if defined(_WIN32)
    localtime_s(&tm_val, &now);
#else
    localtime_r(&now, &tm_val);
#endif
    char buf[32] = {};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return std::string(buf);
}

static std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

static void save_trophies_json_locked() {
    if (g_active_json_path.empty()) return;
    fs::path p = fs::u8path(g_active_json_path);
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "{\n";
    out << "  \"memcard\": \"" << json_escape(g_active_mcd_path) << "\",\n";
    out << "  \"unlocked\": {\n";
    bool first = true;
    for (int i = 0; i < kTrophyCount; ++i) {
        if (!g_state[i].unlocked) continue;
        if (!first) out << ",\n";
        first = false;
        out << "    \"" << kTrophies[i].ra_id << "\": \"" << json_escape(g_state[i].date_str) << "\"";
    }
    out << "\n  }\n}\n";
}

static void load_trophies_json_locked() {
    for (auto& st : g_state) {
        st.unlocked = false;
        st.date_str.clear();
    }
    if (g_active_json_path.empty()) return;
    fs::path p = fs::u8path(g_active_json_path);
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return;

    std::ifstream in(p, std::ios::binary);
    if (!in) return;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    // Lightweight parser for `"625103": "YYYY-MM-DD HH:MM:SS"` pairs inside `"unlocked"`
    const size_t u_pos = content.find("\"unlocked\"");
    size_t pos = (u_pos != std::string::npos) ? u_pos + 10 : 0;
    while (pos < content.size()) {
        const size_t q1 = content.find('"', pos);
        if (q1 == std::string::npos) break;
        const size_t q2 = content.find('"', q1 + 1);
        if (q2 == std::string::npos) break;
        const std::string key = content.substr(q1 + 1, q2 - q1 - 1);
        pos = q2 + 1;

        bool all_digits = !key.empty();
        for (char c : key) {
            if (c < '0' || c > '9') { all_digits = false; break; }
        }
        if (!all_digits) continue;

        const size_t colon = content.find(':', pos);
        if (colon == std::string::npos) break;
        const size_t vq1 = content.find('"', colon + 1);
        if (vq1 == std::string::npos) break;
        const size_t vq2 = content.find('"', vq1 + 1);
        if (vq2 == std::string::npos) break;
        const std::string val = content.substr(vq1 + 1, vq2 - vq1 - 1);
        pos = vq2 + 1;

        const uint32_t raid = static_cast<uint32_t>(std::strtoul(key.c_str(), nullptr, 10));
        for (int i = 0; i < kTrophyCount; ++i) {
            if (kTrophies[i].ra_id == raid) {
                g_state[i].unlocked = true;
                g_state[i].date_str = val.empty() ? "Unlocked" : val;
                break;
            }
        }
    }
}

static std::string path_to_utf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

static void ensure_global_trophies_loaded_locked() {
    if (!g_active_json_path.empty()) return;
    fs::path p = resolve_app_dir() / "saves" / "trophies.json";
    std::error_code ec;
    fs::path norm = fs::weakly_canonical(p, ec);
    const std::string norm_str = path_to_utf8(ec ? p : norm);
    g_active_mcd_path = norm_str;
    g_active_json_path = norm_str;
    load_trophies_json_locked();
}

static void set_active_mcd_locked(const std::string& /*raw_mcd_path*/) {
    ensure_global_trophies_loaded_locked();
}

static void ensure_default_mcd_locked() {
    ensure_global_trophies_loaded_locked();
}

static fs::path cheats_toml_path() {
    return resolve_app_dir() / "cheats.toml";
}

static void ensure_cheats_loaded_locked() {
    if (g_cheats_loaded) return;
    g_cheats_loaded = true;
    for (int i = 0; i < kCheatCount; ++i) {
        g_cheat_enabled[i].store(false, std::memory_order_relaxed);
    }
    std::error_code ec;
    fs::path p = cheats_toml_path();
    if (!fs::is_regular_file(p, ec)) return;
    std::ifstream in(p);
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        };
        trim(k);
        trim(v);
        const bool on = (v == "true" || v == "1");
        for (int i = 0; i < kCheatCount; ++i) {
            if (k == kCheats[i].key) {
                g_cheat_enabled[i].store(on, std::memory_order_relaxed);
                break;
            }
        }
    }
}

static void save_cheats_locked() {
    fs::path p = cheats_toml_path();
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "# Thousand Arms PC — Active Cheats\n[cheats]\n";
    for (int i = 0; i < kCheatCount; ++i) {
        out << kCheats[i].key << " = "
            << (g_cheat_enabled[i].load(std::memory_order_relaxed) ? "true" : "false") << "\n";
    }
}

static void push_unlock_toast(int idx, bool unlocked_platinum = false) {
    char lang[16] = {};
    text_xlate_get_language(lang, sizeof(lang));
    const bool is_ru = (std::strcmp(lang, "ru") == 0);
    const bool is_uk = (std::strcmp(lang, "uk") == 0);
    const TrophySpec& t = kTrophies[idx];
    const char* title = is_ru ? t.title_ru : (is_uk ? t.title_uk : t.title_en);
    char tier_ch = 'B';
    const char* tier_name = "BRONZE TROPHY";
    if (unlocked_platinum) {
        tier_ch = 'P';
        tier_name = is_ru ? "ПЛАТИНОВЫЙ ТРОФЕЙ" : (is_uk ? "ПЛАТИНОВИЙ ТРОФЕЙ" : "PLATINUM TROPHY");
#ifdef __ANDROID__
        title = "Thousand Arms Android";
#else
        title = "Thousand Arms PC";
#endif
    } else if (t.points >= 25) {
        tier_ch = 'G';
        tier_name = is_ru ? "ЗОЛОТОЙ ТРОФЕЙ" : (is_uk ? "ЗОЛОТИЙ ТРОФЕЙ" : "GOLD TROPHY");
    } else if (t.points >= 10) {
        tier_ch = 'S';
        tier_name = is_ru ? "СЕРЕБРЯНЫЙ ТРОФЕЙ" : (is_uk ? "СРІБНИЙ ТРОФЕЙ" : "SILVER TROPHY");
    } else {
        tier_ch = 'B';
        tier_name = is_ru ? "БРОНЗОВЫЙ ТРОФЕЙ" : (is_uk ? "БРОНЗОВИЙ ТРОФЕЙ" : "BRONZE TROPHY");
    }
    char msg[256] = {};
    if (unlocked_platinum) {
        std::snprintf(msg, sizeof(msg), "\x01%c%s\n%s", tier_ch, tier_name, title);
    } else if (is_ru || is_uk) {
        std::snprintf(msg, sizeof(msg), "\x01%c%s (+%d очк.)\n%s", tier_ch, tier_name, t.points, title);
    } else {
        std::snprintf(msg, sizeof(msg), "\x01%c%s (+%d pts)\n%s", tier_ch, tier_name, t.points, title);
    }
    host_osd_push(msg, 4500);
}

static void unlock_in_game_by_ra_id(uint32_t ra_id) {
    int unlocked_idx = -1;
    bool all_unlocked = false;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        ensure_default_mcd_locked();
        for (int i = 0; i < kTrophyCount; ++i) {
            if (kTrophies[i].ra_id == ra_id) {
                if (!g_state[i].unlocked) {
                    g_state[i].unlocked = true;
                    g_state[i].date_str = format_now_timestamp();
                    save_trophies_json_locked();
                    unlocked_idx = i;
                    int cnt = 0;
                    for (int j = 0; j < kTrophyCount; ++j) {
                        if (g_state[j].unlocked) ++cnt;
                    }
                    all_unlocked = (cnt == kTrophyCount);
                }
                break;
            }
        }
    }
    if (unlocked_idx >= 0) {
        push_unlock_toast(unlocked_idx, all_unlocked);
        tapc_ra_notify_unlock(ra_id);
    }
}

static bool item_owned_or_equipped(uint8_t item_id) {
    const uint8_t inv_cnt = psx_mod_read_byte(0x800510B4u + static_cast<uint32_t>(item_id) * 20u + 2u);
    if (inv_cnt > 0u && inv_cnt <= 99u) return true;
    for (uint32_t c = 0; c < 7u; ++c) {
        const uint32_t base = 0x8005F8ACu + c * 52u;
        if (psx_mod_read_byte(base + 32u) == item_id || psx_mod_read_byte(base + 25u) == item_id) {
            return true;
        }
    }
    return false;
}

static void apply_active_cheats_in_ram() {
    // 0: Infinite HP & EP
    if (g_cheat_enabled[0].load(std::memory_order_relaxed)) {
        for (uint32_t c = 0; c < 7u; ++c) {
            const uint32_t base = 0x8005F8ACu + c * 52u;
            const int16_t max_hp = static_cast<int16_t>(psx_mod_read_half(base + 10u));
            const int16_t max_ep = static_cast<int16_t>(psx_mod_read_half(base + 14u));
            if (max_hp > 0 && max_hp <= 9999) {
                psx_mod_write_half(base + 8u, static_cast<uint16_t>(max_hp));
            }
            if (max_ep > 0 && max_ep <= 9999) {
                psx_mod_write_half(base + 12u, static_cast<uint16_t>(max_ep));
            }
        }
    }
    // 1: Max Money (999,999 GP)
    if (g_cheat_enabled[1].load(std::memory_order_relaxed)) {
        psx_mod_write_word(0x8005FA1Cu, 999999u);
    }
    // 2: Max Casino Coins (50,000)
    if (g_cheat_enabled[2].load(std::memory_order_relaxed)) {
        psx_mod_write_half(0x8005F8A8u, 50000u);
    }
    // 3: Max Forging Lv.10 & Charisma
    if (g_cheat_enabled[3].load(std::memory_order_relaxed)) {
        psx_mod_write_byte(0x8005F8A4u, 10u);
        psx_mod_write_byte(0x8005F8A5u, 99u);
        for (uint32_t c = 0; c < 7u; ++c) {
            const uint32_t base = 0x8005F8ACu + c * 52u;
            psx_mod_write_byte(base + 21u, 99u);
            psx_mod_write_byte(base + 22u, 250u);
        }
    }
    // 4: Max Level 99 & Stats
    if (g_cheat_enabled[4].load(std::memory_order_relaxed)) {
        for (uint32_t c = 0; c < 7u; ++c) {
            const uint32_t base = 0x8005F8ACu + c * 52u;
            psx_mod_write_word(base + 4u, 9999999u);
            psx_mod_write_half(base + 10u, 999u);
            psx_mod_write_half(base + 8u,  999u);
            psx_mod_write_half(base + 14u, 999u);
            psx_mod_write_half(base + 12u, 999u);
            psx_mod_write_half(base + 16u, 500u);
            psx_mod_write_half(base + 18u, 500u);
            psx_mod_write_byte(base + 20u, 99u);
        }
    }
    // 5: Unlock All 56 Spells (Meis)
    if (g_cheat_enabled[5].load(std::memory_order_relaxed)) {
        const uint32_t meis_spells = 0x8005F8ACu + 44u;
        psx_mod_write_word(meis_spells + 0u, 0xFFFFFFFFu);
        psx_mod_write_word(meis_spells + 4u, 0x00FFFFFFu);
    }
    // 6: Max Intimacy Lv.10 for all met girls
    if (g_cheat_enabled[6].load(std::memory_order_relaxed)) {
        for (uint32_t g = 0; g < 9u; ++g) {
            const uint8_t cur = psx_mod_read_byte(0x8005F89Au + g);
            if (cur != 0xFFu && cur < 9u) {
                psx_mod_write_byte(0x8005F89Au + g, 9u);
            }
        }
    }
    // 7: Consumable Items x50 (IDs 0..19)
    if (g_cheat_enabled[7].load(std::memory_order_relaxed)) {
        for (uint32_t iid = 0; iid < 20u; ++iid) {
            const uint32_t cnt_va = 0x800510B4u + iid * 20u + 2u;
            if (psx_mod_read_byte(cnt_va) < 50u) {
                psx_mod_write_byte(cnt_va, 50u);
            }
        }
    }
}

static void evaluate_live_ram_trophies() {
    // Story Chapter milestones (`0x8005FA54`, `1..14`)
    const uint8_t chapter = psx_mod_read_byte(0x8005FA54u);
    if (chapter >= 2u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625108u); // Defeat Scimitar Crab
        unlock_in_game_by_ra_id(625110u); // Complete 1st Chapter
    }
    if (chapter >= 3u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625131u); // Jyabil's lesson
        unlock_in_game_by_ra_id(625120u); // Passing the Hammer
        unlock_in_game_by_ra_id(625122u); // First Elemental Beast pact
    }
    if (chapter >= 4u && chapter <= 15u) unlock_in_game_by_ra_id(625123u); // Reach Hatoba
    if (chapter >= 5u && chapter <= 15u) unlock_in_game_by_ra_id(625127u); // Set sail aboard Langoud
    if (chapter >= 6u && chapter <= 15u) unlock_in_game_by_ra_id(625134u); // Defeat Dark Master (Volcanic Island)
    if (chapter >= 7u && chapter <= 15u) unlock_in_game_by_ra_id(625136u); // Defeat Bolt
    if (chapter >= 8u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625141u); // Complete 7th Chapter
        unlock_in_game_by_ra_id(625154u); // Defeat MountHand Wire
    }
    if (chapter >= 9u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625144u); // Fiednod pact
        unlock_in_game_by_ra_id(625146u); // Dark Master (Cloud Manta)
    }
    if (chapter >= 10u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625150u); // Defeat Lavantis
        unlock_in_game_by_ra_id(625160u); // Flareniel pact
    }
    if (chapter >= 11u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625166u); // Defeat Ratchet
        unlock_in_game_by_ra_id(625169u); // Reach Myscatonia
    }
    if (chapter >= 12u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625175u); // Golda pact
        unlock_in_game_by_ra_id(625177u); // Defeat Bearing
    }
    if (chapter >= 13u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625180u); // Dark Master & Jeala (Dianova)
        unlock_in_game_by_ra_id(625182u); // Defeat Shaft
    }
    if (chapter >= 14u && chapter <= 15u) {
        unlock_in_game_by_ra_id(625185u); // Defeat Guardian
    }

    // Quest & Legendary Forged Weapons (`182..188` + `53` Diary + `55` Red Feather)
    if (item_owned_or_equipped(53u))  unlock_in_game_by_ra_id(625103u); // Triumph Legacy (Diary)
    if (item_owned_or_equipped(55u))  unlock_in_game_by_ra_id(625152u); // More Than Money (Red Feather)
    if (item_owned_or_equipped(182u)) unlock_in_game_by_ra_id(625217u); // S.Knight
    if (item_owned_or_equipped(183u)) unlock_in_game_by_ra_id(625218u); // Great Axe
    if (item_owned_or_equipped(184u)) unlock_in_game_by_ra_id(625219u); // Misame
    if (item_owned_or_equipped(185u)) unlock_in_game_by_ra_id(625220u); // A.Heart
    if (item_owned_or_equipped(186u)) unlock_in_game_by_ra_id(625221u); // GaiaMaul
    if (item_owned_or_equipped(187u)) unlock_in_game_by_ra_id(625222u); // GaleEpee
    if (item_owned_or_equipped(188u)) unlock_in_game_by_ra_id(625223u); // School Girl

    // 9 Girls' Intimacy Level 10 (`0x8005F89A..0x8005F8A2`, value 9 == Lv.10, 0xFF == unmet)
    static const uint32_t kGirlTrophyIds[9] = {
        625191u, // 0 (s1=3): Sodina
        625194u, // 1 (s1=4): Wyna
        625204u, // 2 (s1=5): Kyleen
        625213u, // 3 (s1=6): Nelsha
        625197u, // 4 (s1=7): Palma
        625200u, // 5 (s1=8): Mil
        625207u, // 6 (s1=9): Kyoka
        625210u, // 7 (s1=10): Marion
        625216u, // 8 (s1=11): Metalia
    };
    for (uint32_t g = 0; g < 9u; ++g) {
        const uint8_t lv = psx_mod_read_byte(0x8005F89Au + g);
        if (lv >= 9u && lv <= 10u) {
            unlock_in_game_by_ra_id(kGirlTrophyIds[g]);
        }
    }

    // All 56 Spells learned by Meis (`0x8005F8AC + 44`, 64-bit mask)
    const uint64_t spells_lo = psx_mod_read_word(0x8005F8ACu + 44u);
    const uint64_t spells_hi = psx_mod_read_word(0x8005F8ACu + 48u);
    const uint64_t spells_mask = spells_lo | (spells_hi << 32);
    int learned_cnt = 0;
    for (int b = 0; b < 64; ++b) {
        if ((spells_mask >> b) & 1ULL) ++learned_cnt;
    }
    if (learned_cnt >= 56) {
        unlock_in_game_by_ra_id(625226u); // A Touch of Magic
    }

    // Casino / Minigame coin payouts (`0x8005F8A8`)
    const uint16_t cur_coins = psx_mod_read_half(0x8005F8A8u);
    if (!g_coins_seeded) {
        g_prev_coins = cur_coins;
        g_coins_seeded = true;
    } else {
        if (!g_cheat_enabled[2].load(std::memory_order_relaxed) && cur_coins > g_prev_coins) {
            const uint16_t gain = static_cast<uint16_t>(cur_coins - g_prev_coins);
            if (gain >= 600u && gain < 40000u)  unlock_in_game_by_ra_id(625225u);
            if (gain >= 1000u && gain < 40000u) unlock_in_game_by_ra_id(625224u);
        }
        g_prev_coins = cur_coins;
    }
}

static int tapc_trophies_debug_cmd(const char* args, char* reply, int cap) {
    if (args && std::strncmp(args, "unlock:", 7) == 0) {
        const int idx = std::atoi(args + 7);
        tapc_trophy_set_unlocked(idx, 1);
        push_unlock_toast(std::clamp(idx, 0, kTrophyCount - 1));
    } else if (args && std::strncmp(args, "cheat:", 6) == 0) {
        int idx = 0, en = 0;
        if (std::sscanf(args + 6, "%d:%d", &idx, &en) == 2) {
            tapc_cheat_set_enabled(idx, en);
        }
    }
    const std::string esc_mcd = json_escape(tapc_trophies_get_active_memcard_path());
    return std::snprintf(reply, static_cast<size_t>(cap),
                         "{\"total\":%d,\"unlocked\":%d,\"points\":%d,\"max_points\":%d,\"mcd\":\"%s\"}",
                         tapc_trophies_count(),
                         tapc_trophies_unlocked_count(),
                         tapc_trophies_unlocked_points(),
                         tapc_trophies_total_points(),
                         esc_mcd.c_str());
}

static void tapc_launch_editor_impl(const char* disc_hint_path) {
    fs::path app_dir = resolve_app_dir();
    std::error_code ec;
    fs::path bat;
    const fs::path candidates[] = {
        app_dir / "ThousandArmsEditor.bat",
        app_dir.parent_path() / "ThousandArmsEditor.bat",
        fs::current_path(ec) / "ThousandArmsEditor.bat",
    };
    for (const auto& c : candidates) {
        if (!c.empty() && fs::is_regular_file(c, ec)) {
            bat = c;
            break;
        }
    }
    if (bat.empty()) return;

    // Seed mods/editor_project/disc_paths.json with the Launcher's currently selected disc if not set yet
    if (disc_hint_path && *disc_hint_path) {
        fs::path dp = bat.parent_path() / "mods" / "editor_project" / "disc_paths.json";
        if (!fs::is_regular_file(dp, ec)) {
            fs::create_directories(dp.parent_path(), ec);
            std::ofstream out(dp, std::ios::binary | std::ios::trunc);
            if (out) {
                out << "{\n  \"disc1\": \"" << json_escape(disc_hint_path) << "\",\n  \"disc2\": \"\"\n}\n";
            }
        }
    }

#if defined(_WIN32)
    std::wstring wbat = bat.wstring();
    std::wstring wdir = bat.parent_path().wstring();
    ShellExecuteW(nullptr, L"open", wbat.c_str(), nullptr, wdir.c_str(), SW_SHOWNORMAL);
#endif
}

PSX_MOD_CONSTRUCTOR(tapc_register_trophies_cmd) {
    tapc_undub_init();
#ifndef __ANDROID__
    tapc_ra_init();
#endif
    (void)psx_mod_register_command("tapc_trophies", tapc_trophies_debug_cmd);
    static const TapcLauncherBridge kBridge = {
        tapc_trophies_count,
        tapc_trophies_total_points,
        tapc_trophies_unlocked_count,
        tapc_trophies_unlocked_points,
        tapc_trophies_set_active_memcard_path,
        tapc_trophies_get_active_memcard_path,
        tapc_trophy_get_info,
        tapc_trophy_set_unlocked,
        tapc_trophies_unlock_all,
        tapc_cheats_count,
        tapc_cheat_get_info,
        tapc_cheat_set_enabled,
        tapc_voice_get_japanese,
        tapc_voice_set_japanese,
        tapc_voice_hint_us_disc_path,
        tapc_voice_jp_discs_available,
        tapc_ra_login,
        tapc_ra_logout,
        tapc_ra_sync_now,
        tapc_ra_set_hardcore,
        tapc_ra_get_status,
        tapc_launch_editor_impl,
        tapc_qol_check_update_status,
        tapc_qol_get_battery_mode,
        tapc_qol_set_battery_mode,
    };
    launcher_tapc_register_bridge(&kBridge);
}

} // namespace

extern "C" {

void tapc_trophies_cheats_reset(void) {
    tapc_editor_mod_init();
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_cheats_loaded_locked();
    g_tick_counter = 0;
    g_coins_seeded = false;
}

void tapc_trophies_on_game_string(const char* raw_en, unsigned long len) {
    if (!raw_en || len < 6) return;
    std::string_view sv(raw_en, static_cast<size_t>(len));

    // #001 (625103): Triumph Legacy — Examine the Triumph family book/diary in Triumph Manor
    if (sv.find("Brauner's Admonitory") != std::string_view::npos ||
        sv.find("Wisdom of Peis Triumph") != std::string_view::npos ||
        sv.find("Words of Cliff Triumph") != std::string_view::npos ||
        sv.find("The precepts of Brauner") != std::string_view::npos ||
        sv.find("Cliff Triumph's words") != std::string_view::npos) {
        unlock_in_game_by_ra_id(625103u);
    }
    // #002 (625104): Knight in Shining Armor — Comfort Sodina in Kant Village
    if (sv.find("You're the girl from earlier") != std::string_view::npos ||
        sv.find("Dark Acolytes! What are you doing") != std::string_view::npos) {
        unlock_in_game_by_ra_id(625104u);
    }
    // #003 (625105): Following the Family Recipe — Flirting in Boyzby
    if (sv.find("I'm Meis Triumph, the Spirit Blacksmith") != std::string_view::npos) {
        unlock_in_game_by_ra_id(625105u);
    }
}

void tapc_trophies_cheats_tick(void) {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        ensure_cheats_loaded_locked();
        ensure_default_mcd_locked();
    }
    ++g_tick_counter;

    // Active gameplay check: SaveState magic `0x73617A61` ("azas") OR Meis Level `1..99` (`0x8005F8AC + 20`)
    const uint32_t save_magic = psx_mod_read_word(0x80060A78u);
    const uint8_t  meis_lv    = psx_mod_read_byte(0x8005F8ACu + 20u);
    if (save_magic != 0x73617A61u && (meis_lv < 1u || meis_lv > 99u)) {
        g_coins_seeded = false;
        return;
    }

    apply_active_cheats_in_ram();
    tapc_editor_mod_vblank_tick();
    tapc_ra_tick();
    if ((g_tick_counter % 15u) == 0u) {
        evaluate_live_ram_trophies();
    }
}

int tapc_trophies_count(void) {
    return kTrophyCount;
}

int tapc_trophies_total_points(void) {
    int sum = 0;
    for (const auto& t : kTrophies) sum += t.points;
    return sum;
}

int tapc_trophies_unlocked_count(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    int cnt = 0;
    for (const auto& st : g_state) {
        if (st.unlocked) ++cnt;
    }
    return cnt;
}

int tapc_trophies_unlocked_points(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    int pts = 0;
    for (int i = 0; i < kTrophyCount; ++i) {
        if (g_state[i].unlocked) pts += kTrophies[i].points;
    }
    return pts;
}

void tapc_trophies_set_active_memcard_path(const char* mcd_path) {
    std::lock_guard<std::mutex> lk(g_mtx);
    set_active_mcd_locked(mcd_path ? mcd_path : "");
}

const char* tapc_trophies_get_active_memcard_path(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    return g_active_mcd_path.c_str();
}

int tapc_trophy_get_info(int idx,
                         uint32_t* out_ra_id,
                         int* out_points,
                         const char** out_type,
                         const char** out_title,
                         const char** out_desc,
                         int* out_unlocked,
                         const char** out_unlock_date,
                         const char* lang) {
    if (idx < 0 || idx >= kTrophyCount) return 0;
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    const TrophySpec& t = kTrophies[idx];
    const bool is_ru = (lang && std::strcmp(lang, "ru") == 0);
    const bool is_uk = (lang && std::strcmp(lang, "uk") == 0);
    if (out_ra_id)  *out_ra_id  = t.ra_id;
    if (out_points) *out_points = t.points;
    if (out_type)   *out_type   = t.category;
    if (out_title)  *out_title  = is_ru ? t.title_ru : (is_uk ? t.title_uk : t.title_en);
    if (out_desc)   *out_desc   = is_ru ? t.desc_ru  : (is_uk ? t.desc_uk  : t.desc_en);
    if (out_unlocked)    *out_unlocked    = g_state[idx].unlocked ? 1 : 0;
    if (out_unlock_date) *out_unlock_date = g_state[idx].date_str.c_str();
    return 1;
}

void tapc_trophy_set_unlocked(int idx, int unlocked) {
    if (idx < 0 || idx >= kTrophyCount) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    if (unlocked) {
        if (!g_state[idx].unlocked || g_state[idx].date_str.empty()) {
            g_state[idx].date_str = format_now_timestamp();
        }
        g_state[idx].unlocked = true;
    } else {
        g_state[idx].unlocked = false;
        g_state[idx].date_str.clear();
    }
    save_trophies_json_locked();
}

void tapc_trophies_unlock_all(int unlocked) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    const std::string ts = format_now_timestamp();
    for (int i = 0; i < kTrophyCount; ++i) {
        if (unlocked) {
            if (!g_state[i].unlocked) g_state[i].date_str = ts;
            g_state[i].unlocked = true;
        } else {
            g_state[i].unlocked = false;
            g_state[i].date_str.clear();
        }
    }
    save_trophies_json_locked();
}

int tapc_trophies_merge_from_ra(uint32_t ra_id, const char* date_str) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    for (int i = 0; i < kTrophyCount; ++i) {
        if (kTrophies[i].ra_id == ra_id) {
            if (!g_state[i].unlocked) {
                g_state[i].unlocked = true;
                g_state[i].date_str = (date_str && *date_str) ? date_str : format_now_timestamp();
                save_trophies_json_locked();
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

int tapc_trophies_collect_unlocked_ra_ids(uint32_t* out_ids, int max_ids) {
    if (!out_ids || max_ids <= 0) return 0;
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    int n = 0;
    for (int i = 0; i < kTrophyCount && n < max_ids; ++i) {
        if (g_state[i].unlocked) {
            out_ids[n++] = kTrophies[i].ra_id;
        }
    }
    return n;
}

int tapc_trophies_import_legacy_files(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_default_mcd_locked();
    fs::path saves_dir = resolve_app_dir() / "saves";
    std::error_code ec;
    if (!fs::is_directory(saves_dir, ec)) return 0;
    int imported = 0;
    for (const auto& entry : fs::directory_iterator(saves_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().string();
        if (fname == "trophies.json") continue;
        if (fname.size() <= 14 || fname.substr(fname.size() - 14) != ".trophies.json") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        if (!in) continue;
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const size_t u_pos = content.find("\"unlocked\"");
        size_t pos = (u_pos != std::string::npos) ? u_pos + 10 : 0;
        while (pos < content.size()) {
            const size_t q1 = content.find('"', pos);
            if (q1 == std::string::npos) break;
            const size_t q2 = content.find('"', q1 + 1);
            if (q2 == std::string::npos) break;
            const std::string key = content.substr(q1 + 1, q2 - q1 - 1);
            pos = q2 + 1;
            bool all_digits = !key.empty();
            for (char c : key) if (c < '0' || c > '9') { all_digits = false; break; }
            if (!all_digits) continue;
            const size_t colon = content.find(':', pos);
            if (colon == std::string::npos) break;
            const size_t vq1 = content.find('"', colon + 1);
            if (vq1 == std::string::npos) break;
            const size_t vq2 = content.find('"', vq1 + 1);
            if (vq2 == std::string::npos) break;
            const std::string val = content.substr(vq1 + 1, vq2 - vq1 - 1);
            pos = vq2 + 1;
            const uint32_t raid = static_cast<uint32_t>(std::strtoul(key.c_str(), nullptr, 10));
            for (int i = 0; i < kTrophyCount; ++i) {
                if (kTrophies[i].ra_id == raid && !g_state[i].unlocked) {
                    g_state[i].unlocked = true;
                    g_state[i].date_str = val.empty() ? "Unlocked" : val;
                    ++imported;
                    break;
                }
            }
        }
    }
    if (imported > 0) save_trophies_json_locked();
    return imported;
}

int tapc_cheats_any_enabled(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_cheats_loaded_locked();
    for (int i = 0; i < kCheatCount; ++i) {
        if (g_cheat_enabled[i].load(std::memory_order_relaxed)) return 1;
    }
    return 0;
}

int tapc_cheats_count(void) {
    return kCheatCount;
}

int tapc_cheat_get_info(int idx,
                        const char** out_title,
                        const char** out_desc,
                        int* out_enabled,
                        const char* lang) {
    if (idx < 0 || idx >= kCheatCount) return 0;
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_cheats_loaded_locked();
    const CheatSpec& c = kCheats[idx];
    const bool is_ru = (lang && std::strcmp(lang, "ru") == 0);
    const bool is_uk = (lang && std::strcmp(lang, "uk") == 0);
    if (out_title)   *out_title   = is_ru ? c.title_ru : (is_uk ? c.title_uk : c.title_en);
    if (out_desc)    *out_desc    = is_ru ? c.desc_ru  : (is_uk ? c.desc_uk  : c.desc_en);
    if (out_enabled) *out_enabled = g_cheat_enabled[idx].load(std::memory_order_relaxed) ? 1 : 0;
    return 1;
}

void tapc_cheat_set_enabled(int idx, int enabled) {
    if (idx < 0 || idx >= kCheatCount) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    ensure_cheats_loaded_locked();
    g_cheat_enabled[idx].store(enabled != 0, std::memory_order_relaxed);
    save_cheats_locked();
}

} // extern "C"
