#include "tapc_editor_mod.h"

#include "host_osd.h"
#include "mod_plugins.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct CharOverride {
    int slot = -1;
    int hp = 0;
    int max_hp = 0;
    int ep = 0;
    int max_ep = 0;
    int intimacy = -1;
    bool override_ram = false;
};

struct QuestAction {
    std::string type;
    std::string param;
};

struct CustomQuest {
    std::string id;
    std::string title;
    bool enabled = false;
    bool fired = false;
    std::string trigger_type;
    std::string trigger_value;
    std::vector<QuestAction> actions;
};

struct ItemGrant {
    int id = 0;
    int qty = 1;
};

bool g_mod_enabled = false;
std::string g_mod_name;
std::vector<CharOverride> g_chars;
std::vector<ItemGrant> g_items;
std::vector<CustomQuest> g_quests;
bool g_prev_f11 = false;
bool g_prev_ctrl_f11 = false;
bool g_announced = false;

fs::path find_mod_dir() {
    std::error_code ec;
    const fs::path candidates[] = {
        fs::current_path(ec) / "mods" / "editor_project",
        fs::current_path(ec).parent_path() / "mods" / "editor_project",
    };
    for (const auto& c : candidates) {
        if (fs::is_directory(c, ec)) return c;
    }
    return candidates[0];
}

std::string read_text_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string json_get_string(const std::string& obj, const std::string& key) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return {};
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return {};
    pos = obj.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    std::string out;
    for (size_t i = pos + 1; i < obj.size(); ++i) {
        if (obj[i] == '\\' && i + 1 < obj.size()) {
            out.push_back(obj[++i]);
        } else if (obj[i] == '"') {
            break;
        } else {
            out.push_back(obj[i]);
        }
    }
    return out;
}

bool json_get_bool(const std::string& obj, const std::string& key, bool def) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return def;
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return def;
    while (++pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) {}
    if (obj.compare(pos, 4, "true") == 0) return true;
    if (obj.compare(pos, 5, "false") == 0) return false;
    return def;
}

int json_get_int(const std::string& obj, const std::string& key, int def) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return def;
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return def;
    while (++pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) {}
    return std::atoi(obj.c_str() + pos);
}

std::vector<std::string> split_json_objects(const std::string& arr) {
    std::vector<std::string> out;
    int depth = 0;
    bool in_str = false;
    size_t start = std::string::npos;
    for (size_t i = 0; i < arr.size(); ++i) {
        const char c = arr[i];
        if (c == '"' && (i == 0 || arr[i - 1] != '\\')) in_str = !in_str;
        if (in_str) continue;
        if (c == '{') {
            if (depth == 0) start = i;
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0 && start != std::string::npos) {
                out.push_back(arr.substr(start, i - start + 1));
                start = std::string::npos;
            }
        }
    }
    return out;
}

void load_all() {
    g_mod_enabled = false;
    g_chars.clear();
    g_items.clear();
    g_quests.clear();

    const fs::path dir = find_mod_dir();
    const std::string proj = read_text_file(dir / "project.json");
    if (proj.empty()) return;

    g_mod_enabled = json_get_bool(proj, "enabled", false);
    g_mod_name = json_get_string(proj, "name");
    if (!g_mod_enabled) return;

    // Load characters.json
    const std::string chars_txt = read_text_file(dir / "characters.json");
    for (const auto& obj : split_json_objects(chars_txt)) {
        CharOverride c;
        c.slot = json_get_int(obj, "slot", -1);
        c.hp = json_get_int(obj, "hp", 0);
        c.max_hp = json_get_int(obj, "max_hp", 0);
        c.ep = json_get_int(obj, "ep", 0);
        c.max_ep = json_get_int(obj, "max_ep", 0);
        c.intimacy = json_get_int(obj, "intimacy", -1);
        c.override_ram = json_get_bool(obj, "override_ram", false);
        if (c.override_ram && c.slot >= 0 && c.slot < 7) {
            g_chars.push_back(c);
        }
    }

    // Load items_weapons.json
    const std::string it_txt = read_text_file(dir / "items_weapons.json");
    for (const auto& obj : split_json_objects(it_txt)) {
        if (json_get_bool(obj, "give_in_ram", false)) {
            ItemGrant g;
            g.id = json_get_int(obj, "id", 0);
            g.qty = std::clamp(json_get_int(obj, "qty", 1), 1, 99);
            if (g.id > 0 && g.id < 250) g_items.push_back(g);
        }
    }

    // Load quests_events.json
    const std::string q_txt = read_text_file(dir / "quests_events.json");
    for (const auto& obj : split_json_objects(q_txt)) {
        CustomQuest q;
        q.id = json_get_string(obj, "id");
        q.title = json_get_string(obj, "title");
        q.enabled = json_get_bool(obj, "enabled", false);
        q.trigger_type = json_get_string(obj, "trigger_type");
        q.trigger_value = json_get_string(obj, "trigger_value");
        const size_t ap = obj.find("\"actions\"");
        if (ap != std::string::npos) {
            const size_t lb = obj.find('[', ap);
            const size_t rb = obj.find(']', lb == std::string::npos ? ap : lb);
            if (lb != std::string::npos && rb != std::string::npos) {
                for (const auto& aobj : split_json_objects(obj.substr(lb, rb - lb + 1))) {
                    QuestAction act;
                    act.type = json_get_string(aobj, "type");
                    act.param = json_get_string(aobj, "param");
                    if (!act.type.empty()) q.actions.push_back(std::move(act));
                }
            }
        }
        if (q.enabled) g_quests.push_back(std::move(q));
    }
}

void execute_quest_actions(const CustomQuest& q) {
    for (const auto& a : q.actions) {
        if (a.type == "show_osd") {
            host_osd_push(a.param.c_str(), 4000);
        } else if (a.type == "give_gp") {
            const uint32_t add = static_cast<uint32_t>(std::max(0, std::atoi(a.param.c_str())));
            const uint32_t cur = psx_mod_read_word(0x8005FA1Cu);
            psx_mod_write_word(0x8005FA1Cu, std::min<uint32_t>(999999u, cur + add));
        } else if (a.type == "heal_party") {
            for (uint32_t c = 0; c < 7u; ++c) {
                const uint32_t base = 0x8005F8ACu + c * 52u;
                const uint16_t mhp = psx_mod_read_half(base + 10u);
                const uint16_t mep = psx_mod_read_half(base + 14u);
                if (mhp > 0 && mhp <= 9999) psx_mod_write_half(base + 8u, mhp);
                if (mep > 0 && mep <= 9999) psx_mod_write_half(base + 12u, mep);
            }
        } else if (a.type == "set_intimacy") {
            const int v = std::clamp(std::atoi(a.param.c_str()), 0, 9);
            psx_mod_write_byte(0x8005F89Au, static_cast<uint8_t>(v));
        }
    }
}

}  // namespace

extern "C" {

void tapc_editor_mod_init(void) {
    load_all();
    g_announced = false;
}

void tapc_editor_mod_reload(void) {
    load_all();
    char msg[160];
    std::snprintf(msg, sizeof(msg), "Studio Mod Reloaded: %s (%zu chars, %zu quests)",
                  g_mod_name.empty() ? "OFF" : g_mod_name.c_str(),
                  g_chars.size(), g_quests.size());
    host_osd_push(msg, 2800);
}

void tapc_editor_mod_vblank_tick(void) {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const bool ctrl = keys && (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]);
    const bool f11 = keys && keys[SDL_SCANCODE_F11];
    const bool ctrl_f11 = ctrl && f11;

    if (ctrl_f11 && !g_prev_ctrl_f11) {
        tapc_editor_mod_reload();
    }
    g_prev_ctrl_f11 = ctrl_f11;

    if (!g_mod_enabled) {
        g_prev_f11 = f11;
        return;
    }

    if (!g_announced && (!g_chars.empty() || !g_quests.empty())) {
        g_announced = true;
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Studio Mod Active: %s (Ctrl+F11 reload)", g_mod_name.c_str());
        host_osd_push(msg, 3000);
    }

    // Apply RAM character stat overrides
    for (const auto& c : g_chars) {
        const uint32_t base = 0x8005F8ACu + static_cast<uint32_t>(c.slot) * 52u;
        if (c.max_hp > 0 && c.max_hp <= 9999) psx_mod_write_half(base + 10u, static_cast<uint16_t>(c.max_hp));
        if (c.hp > 0 && c.hp <= 9999)         psx_mod_write_half(base + 8u,  static_cast<uint16_t>(c.hp));
        if (c.max_ep > 0 && c.max_ep <= 9999) psx_mod_write_half(base + 14u, static_cast<uint16_t>(c.max_ep));
        if (c.ep > 0 && c.ep <= 9999)         psx_mod_write_half(base + 12u, static_cast<uint16_t>(c.ep));
    }

    // Apply RAM item/weapon grants
    for (const auto& it : g_items) {
        const uint32_t addr = 0x800510B4u + static_cast<uint32_t>(it.id) * 20u + 2u;
        const uint8_t cur = psx_mod_read_byte(addr);
        if (cur < static_cast<uint8_t>(it.qty)) {
            psx_mod_write_byte(addr, static_cast<uint8_t>(it.qty));
        }
    }

    // Evaluate Custom Quests & Events
    const bool f11_edge = (!ctrl && f11 && !g_prev_f11);
    const uint32_t cur_gp = psx_mod_read_word(0x8005FA1Cu);
    for (auto& q : g_quests) {
        if (q.trigger_type == "hotkey") {
            if (f11_edge) execute_quest_actions(q);
        } else if (q.trigger_type == "min_gp" && !q.fired) {
            const uint32_t need = static_cast<uint32_t>(std::max(0, std::atoi(q.trigger_value.c_str())));
            if (cur_gp >= need) {
                q.fired = true;
                execute_quest_actions(q);
            }
        }
    }

    g_prev_f11 = f11;
}

}  // extern "C"
