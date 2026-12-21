#include "tapc_qol.h"
#include "tapc_hd_title.h"

#include "gpu.h"
#include "mod_plugins.h"
#include "psx_sdl.h"
#include "savestate.h"
#include "text_xlate.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace {

namespace fs = std::filesystem;

static uint64_t now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

static std::string current_lang() {
    char buf[32] = {};
    text_xlate_get_language(buf, sizeof(buf));
    return buf[0] ? std::string(buf) : std::string("en");
}

static fs::path qol_config_path() {
#ifdef _WIN32
    wchar_t exe_buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(exe_buf).parent_path() / "qol_config.toml";
    }
#endif
    return fs::path("qol_config.toml");
}

// Persistent QoL settings
std::mutex g_qol_mtx;
std::atomic<int> g_speed_mult{1};         // 1, 2, 3
std::atomic<int> g_no_encounters{0};      // 0/1
std::atomic<int> g_autosave_enabled{0};   // 0 by default (opt-in via F8 so zero surprise disk I/O stutters)
std::atomic<int> g_intimacy_hud{0};       // 0/1 (toggled with F3, also auto-pulses on delta)
std::atomic<int> g_minimap_enabled{0};    // 0/1 (toggled with F2)
std::atomic<int> g_smooth_cam{1};         // 1 by default (60 FPS camera interpolation)
std::atomic<int> g_battery_mode{0};       // 0/1 (Launcher Battery/Low-Power Mode: PGXP off, Rewind off, 2x max)
std::atomic<int> g_pad_style_override{-1}; // -1 = Auto SDL3, 0..3 = manual override
std::atomic<int> g_pad_style_detected{TAPC_PAD_STYLE_PS};
std::atomic<int> g_toast_active_flag{0};
std::atomic<int> g_intimacy_pulse_flag{0};

// Toast state
std::string g_toast_text;
uint64_t    g_toast_until_ms = 0;

// Intimacy tracker (7 heroines at 0x8005F89A..0x8005F8A0)
uint8_t  g_prev_intimacy[7] = {0, 0, 0, 0, 0, 0, 0};
bool     g_intimacy_seeded = false;
int      g_last_intimacy_idx = -1;
int      g_last_intimacy_delta = 0;
uint64_t g_last_intimacy_ms = 0;

// Auto-save tracker (uses dedicated slot SAVESTATE_SLOTS - 1, never touches SAVESTATE_QUICK_SLOT)
uint64_t g_last_autosave_ms = 0;
uint8_t  g_prev_chapter = 0;
uint32_t g_tick_counter = 0;

// Async GitHub Release Update Checker (#12)
std::atomic<bool> g_upd_started{false};
std::atomic<int>  g_upd_available{0};
std::mutex        g_upd_mtx;
std::string       g_upd_tag;
std::string       g_upd_url = "https://github.com/Santolege/ThousandArmsPC/releases/latest";

static void parse_semver(const std::string& tag, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    const char* s = tag.c_str();
    if (*s == 'v' || *s == 'V') ++s;
    std::sscanf(s, "%d.%d.%d", &out[0], &out[1], &out[2]);
}

static bool is_tag_newer(const std::string& remote, const std::string& local) {
    int r[3], l[3];
    parse_semver(remote, r);
    parse_semver(local, l);
    for (int i = 0; i < 3; ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    return false;
}

static void run_github_update_check_thread() {
#ifdef _WIN32
    HINTERNET hSession = WinHttpOpen(L"ThousandArmsPC/2.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return;
    WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 3000);
    HINTERNET hConnect = WinHttpConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return;
    }
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, L"GET", L"/repos/Santolege/ThousandArmsPC/releases/latest",
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }
    WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json\r\n", -1L, WINHTTP_ADDREQ_FLAG_ADD);
    std::string body;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0, status_sz = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (body.size() > 65536) break;
                size_t old_sz = body.size();
                body.resize(old_sz + avail);
                DWORD read_n = 0;
                if (!WinHttpReadData(hRequest, body.data() + old_sz, avail, &read_n)) break;
                body.resize(old_sz + read_n);
            }
        }
    }
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    // Extract "tag_name":"vX.Y.Z"
    const size_t pos = body.find("\"tag_name\"");
    if (pos != std::string::npos) {
        const size_t q1 = body.find('"', body.find(':', pos) + 1);
        const size_t q2 = (q1 != std::string::npos) ? body.find('"', q1 + 1) : std::string::npos;
        if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
            std::string tag = body.substr(q1 + 1, q2 - q1 - 1);
            if (is_tag_newer(tag, TAPC_APP_VERSION_TAG)) {
                std::lock_guard<std::mutex> lk(g_upd_mtx);
                g_upd_tag = tag;
                g_upd_url = "https://github.com/Santolege/ThousandArmsPC/releases/tag/" + tag;
                g_upd_available.store(1, std::memory_order_relaxed);
            }
        }
    }
#endif
}

static void save_qol_config() {
    std::ofstream fp(qol_config_path(), std::ios::binary | std::ios::trunc);
    if (!fp) return;
    fp << "# Thousand Arms PC Quality-of-Life Settings\n";
    fp << "speed_multiplier = " << g_speed_mult.load() << "\n";
    fp << "no_encounters = " << g_no_encounters.load() << "\n";
    fp << "autosave_enabled = " << g_autosave_enabled.load() << "\n";
    fp << "intimacy_hud = " << g_intimacy_hud.load() << "\n";
    fp << "minimap_enabled = " << g_minimap_enabled.load() << "\n";
    fp << "smooth_cam = " << g_smooth_cam.load() << "\n";
    fp << "battery_mode = " << g_battery_mode.load() << "\n";
    fp << "pad_style_override = " << g_pad_style_override.load() << "\n";
}

static void load_qol_config() {
    std::ifstream fp(qol_config_path());
    if (!fp) return;
    std::string line;
    while (std::getline(fp, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
        };
        trim(k); trim(v);
        int iv = std::atoi(v.c_str());
        if (k == "speed_multiplier") g_speed_mult.store(std::clamp(iv, 1, 3));
        else if (k == "no_encounters") g_no_encounters.store(iv ? 1 : 0);
        else if (k == "autosave_enabled") g_autosave_enabled.store(iv ? 1 : 0);
        else if (k == "intimacy_hud") g_intimacy_hud.store(iv ? 1 : 0);
        else if (k == "minimap_enabled") g_minimap_enabled.store(iv ? 1 : 0);
        else if (k == "smooth_cam") g_smooth_cam.store(iv ? 1 : 0);
        else if (k == "battery_mode") g_battery_mode.store(iv ? 1 : 0);
        else if (k == "pad_style_override") g_pad_style_override.store(std::clamp(iv, -1, 3));
    }
}

static void detect_sdl_gamepad_style() {
#if defined(PSX_SDL3)
    int count = 0;
    SDL_JoystickID* pads = SDL_GetGamepads(&count);
    if (pads && count > 0) {
        SDL_GamepadType gtype = SDL_GetGamepadTypeForID(pads[0]);
        int style = TAPC_PAD_STYLE_PS;
        if (gtype == SDL_GAMEPAD_TYPE_XBOX360 || gtype == SDL_GAMEPAD_TYPE_XBOXONE) {
            style = TAPC_PAD_STYLE_XBOX;
        } else if (gtype == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO ||
                   gtype == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
                   gtype == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ||
                   gtype == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) {
            style = TAPC_PAD_STYLE_NINTENDO;
        } else if (gtype == SDL_GAMEPAD_TYPE_PS3 ||
                   gtype == SDL_GAMEPAD_TYPE_PS4 ||
                   gtype == SDL_GAMEPAD_TYPE_PS5) {
            style = TAPC_PAD_STYLE_PS;
        }
        g_pad_style_detected.store(style, std::memory_order_relaxed);
    }
    if (pads) SDL_free(pads);
#endif
}

} // namespace

extern "C" {

void tapc_qol_init(void) {
    static std::atomic<bool> s_inited{false};
    if (!s_inited.exchange(true)) {
#ifdef _WIN32
        // Explicitly opt out of Windows 11 EcoQoS / Efficiency Mode power throttling
        // so Windows never caps CPU clock speed for Thousand Arms PC.exe.
        using PfnSetProcInfo = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
        if (auto pfn = reinterpret_cast<PfnSetProcInfo>(
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation"))) {
            PROCESS_POWER_THROTTLING_STATE pts{};
            pts.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            pts.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
            pts.StateMask = 0; // 0 = High Performance (disable EcoQoS throttling)
            pfn(GetCurrentProcess(), ProcessPowerThrottling, &pts, sizeof(pts));
        }
        SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif
        load_qol_config();
    }
}

void tapc_qol_reset(void) {
    tapc_qol_init();
    std::lock_guard<std::mutex> lk(g_qol_mtx);
    g_intimacy_seeded = false;
    g_last_intimacy_idx = -1;
    g_last_intimacy_delta = 0;
    g_last_intimacy_ms = 0;
    g_last_autosave_ms = now_ms();
    g_prev_chapter = 0;
    g_tick_counter = 0;
    g_toast_text.clear();
    g_toast_until_ms = 0;
    g_toast_active_flag.store(0, std::memory_order_relaxed);
    g_intimacy_pulse_flag.store(0, std::memory_order_relaxed);
}

int tapc_qol_hud_any_active(void) {
    return (g_toast_active_flag.load(std::memory_order_relaxed) != 0 ||
            g_intimacy_hud.load(std::memory_order_relaxed) != 0 ||
            g_intimacy_pulse_flag.load(std::memory_order_relaxed) != 0 ||
            g_minimap_enabled.load(std::memory_order_relaxed) != 0) ? 1 : 0;
}

void tapc_qol_poll_gamepad_main_thread(void) {
    detect_sdl_gamepad_style();
}

static int classify_gpu_name_discrete(const char* name) {
    if (!name || !name[0]) return 0;
    std::string s(name);
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    // Discrete GPU markers (NVIDIA GeForce/RTX/GTX/Quadro, AMD Radeon RX/Pro/R9/R7, Intel Arc)
    if (s.find("nvidia") != std::string::npos ||
        s.find("geforce") != std::string::npos ||
        s.find("quadro") != std::string::npos ||
        s.find("radeon rx") != std::string::npos ||
        s.find("radeon pro") != std::string::npos ||
        s.find("radeon r9") != std::string::npos ||
        s.find("radeon r7") != std::string::npos ||
        s.find("radeon hd 7") != std::string::npos ||
        s.find("radeon hd 8") != std::string::npos ||
        s.find("intel(r) arc") != std::string::npos ||
        s.find("intel arc") != std::string::npos) {
        return 1;
    }
    return 0;
}

int tapc_qol_is_gl_renderer_discrete(const char* gl_renderer) {
    return classify_gpu_name_discrete(gl_renderer);
}

int tapc_qol_detect_discrete_gpu(void) {
    static std::atomic<int> s_cached{-1};
    int v = s_cached.load(std::memory_order_relaxed);
    if (v >= 0) return v;
    int discrete = 0;
#ifdef _WIN32
    DISPLAY_DEVICEA dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesA(nullptr, i, &dd, 0); ++i) {
        if (classify_gpu_name_discrete(dd.DeviceString)) {
            discrete = 1;
            break;
        }
        std::memset(&dd, 0, sizeof(dd));
        dd.cb = sizeof(dd);
    }
#endif
    s_cached.store(discrete, std::memory_order_relaxed);
    return discrete;
}

int tapc_qol_get_battery_mode(void) {
    tapc_qol_init();
    return g_battery_mode.load(std::memory_order_relaxed);
}

void tapc_qol_set_battery_mode(int enabled) {
    tapc_qol_init();
    g_battery_mode.store(enabled ? 1 : 0, std::memory_order_relaxed);
    save_qol_config();
}

int tapc_qol_check_update_status(char* out_tag, int tag_cap, char* out_url, int url_cap) {
    if (!g_upd_started.exchange(true)) {
        std::thread(run_github_update_check_thread).detach();
    }
    if (!g_upd_available.load(std::memory_order_relaxed)) return 0;
    std::lock_guard<std::mutex> lk(g_upd_mtx);
    if (out_tag && tag_cap > 0) std::snprintf(out_tag, static_cast<size_t>(tag_cap), "%s", g_upd_tag.c_str());
    if (out_url && url_cap > 0) std::snprintf(out_url, static_cast<size_t>(url_cap), "%s", g_upd_url.c_str());
    return 1;
}

void tapc_qol_push_toast(const char* utf8_msg, int duration_ms) {
    if (!utf8_msg || !utf8_msg[0]) return;
    std::lock_guard<std::mutex> lk(g_qol_mtx);
    g_toast_text = utf8_msg;
    g_toast_until_ms = now_ms() + static_cast<uint64_t>(std::max(500, duration_ms));
    g_toast_active_flag.store(1, std::memory_order_relaxed);
}

int tapc_qol_get_speed_multiplier(void) {
    return g_speed_mult.load(std::memory_order_relaxed);
}

void tapc_qol_cycle_speed(void) {
    tapc_qol_init();
    int cur = g_speed_mult.load(std::memory_order_relaxed);
    int nxt = (cur == 1) ? 2 : ((cur == 2) ? 3 : 1);
    g_speed_mult.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    char buf[96];
    if (lang == "ru") std::snprintf(buf, sizeof(buf), "Скорость игры / боёв: %dx", nxt);
    else if (lang == "uk") std::snprintf(buf, sizeof(buf), "Швидкість гри / боїв: %dx", nxt);
    else std::snprintf(buf, sizeof(buf), "Game / Battle Speed: %dx", nxt);
    tapc_qol_push_toast(buf, 2200);
}

int tapc_qol_get_no_encounters(void) {
    return g_no_encounters.load(std::memory_order_relaxed);
}

void tapc_qol_toggle_no_encounters(void) {
    tapc_qol_init();
    int nxt = g_no_encounters.load(std::memory_order_relaxed) ? 0 : 1;
    g_no_encounters.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    if (lang == "ru") tapc_qol_push_toast(nxt ? "Случайные бои: ОТКЛ" : "Случайные бои: ВКЛ", 2200);
    else if (lang == "uk") tapc_qol_push_toast(nxt ? "Випадкові бої: ВИМК" : "Випадкові бої: УВІМК", 2200);
    else tapc_qol_push_toast(nxt ? "Random Encounters: OFF" : "Random Encounters: ON", 2200);
}

int tapc_qol_get_autosave_enabled(void) {
    return g_autosave_enabled.load(std::memory_order_relaxed);
}

void tapc_qol_toggle_autosave(void) {
    tapc_qol_init();
    int nxt = g_autosave_enabled.load(std::memory_order_relaxed) ? 0 : 1;
    g_autosave_enabled.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    if (lang == "ru") tapc_qol_push_toast(nxt ? "Автосохранение: ВКЛ (Слот 8)" : "Автосохранение: ОТКЛ", 2200);
    else if (lang == "uk") tapc_qol_push_toast(nxt ? "Автозбереження: УВІМК (Слот 8)" : "Автозбереження: ВИМК", 2200);
    else tapc_qol_push_toast(nxt ? "Auto-Save: ON (Slot 8)" : "Auto-Save: OFF", 2200);
}

void tapc_qol_notify_savestate(int slot, int is_save, int ok) {
    if (!ok) return;
    const std::string lang = current_lang();
    const bool is_quick = (slot == SAVESTATE_QUICK_SLOT);
    const bool is_auto  = (slot == (SAVESTATE_SLOTS - 1));
    char buf[128];
    if (is_auto && is_save) {
        if (lang == "ru") std::snprintf(buf, sizeof(buf), "Автосохранение выполнено (Слот %d)", slot + 1);
        else if (lang == "uk") std::snprintf(buf, sizeof(buf), "Автозбереження виконано (Слот %d)", slot + 1);
        else std::snprintf(buf, sizeof(buf), "Auto-Saved (Slot %d)", slot + 1);
    } else if (is_quick) {
        if (lang == "ru") std::snprintf(buf, sizeof(buf), "%s", is_save ? "Быстрое сохранение готово" : "Быстрая загрузка выполнена");
        else if (lang == "uk") std::snprintf(buf, sizeof(buf), "%s", is_save ? "Швидке збереження готове" : "Швидке завантаження виконано");
        else std::snprintf(buf, sizeof(buf), "%s", is_save ? "Quick Save Complete" : "Quick Load Complete");
    } else {
        if (lang == "ru") std::snprintf(buf, sizeof(buf), "%s (Слот %d)", is_save ? "Сохранено" : "Загружено", slot + 1);
        else if (lang == "uk") std::snprintf(buf, sizeof(buf), "%s (Слот %d)", is_save ? "Збережено" : "Завантажено", slot + 1);
        else std::snprintf(buf, sizeof(buf), "%s (Slot %d)", is_save ? "State Saved" : "State Loaded", slot + 1);
    }
    tapc_qol_push_toast(buf, 2200);
}

int tapc_qol_get_intimacy_hud(void) {
    return g_intimacy_hud.load(std::memory_order_relaxed);
}

void tapc_qol_toggle_intimacy_hud(void) {
    tapc_qol_init();
    int nxt = g_intimacy_hud.load(std::memory_order_relaxed) ? 0 : 1;
    g_intimacy_hud.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    if (lang == "ru") tapc_qol_push_toast(nxt ? "Индикатор близости: ВКЛ" : "Индикатор близости: ОТКЛ", 2000);
    else if (lang == "uk") tapc_qol_push_toast(nxt ? "Індикатор близькості: УВІМК" : "Індикатор близькості: ВИМК", 2000);
    else tapc_qol_push_toast(nxt ? "Intimacy HUD: ON" : "Intimacy HUD: OFF", 2000);
}

int tapc_qol_get_minimap_enabled(void) {
    return g_minimap_enabled.load(std::memory_order_relaxed);
}

void tapc_qol_toggle_minimap(void) {
    tapc_qol_init();
    int nxt = g_minimap_enabled.load(std::memory_order_relaxed) ? 0 : 1;
    g_minimap_enabled.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    if (lang == "ru") tapc_qol_push_toast(nxt ? "HD-Миникарта и компас: ВКЛ" : "HD-Миникарта и компас: ОТКЛ", 2000);
    else if (lang == "uk") tapc_qol_push_toast(nxt ? "HD-Мінікарта і компас: УВІМК" : "HD-Мінікарта і компас: ВИМК", 2000);
    else tapc_qol_push_toast(nxt ? "HD Minimap & Compass: ON" : "HD Minimap & Compass: OFF", 2000);
}

int tapc_qol_get_smooth_cam(void) {
    return g_smooth_cam.load(std::memory_order_relaxed);
}

void tapc_qol_toggle_smooth_cam(void) {
    tapc_qol_init();
    int nxt = g_smooth_cam.load(std::memory_order_relaxed) ? 0 : 1;
    g_smooth_cam.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    const std::string lang = current_lang();
    if (lang == "ru") tapc_qol_push_toast(nxt ? "60 FPS сглаживание камеры: ВКЛ" : "60 FPS сглаживание камеры: ОТКЛ", 2200);
    else if (lang == "uk") tapc_qol_push_toast(nxt ? "60 FPS згладжування камери: УВІМК" : "60 FPS згладжування камери: ВИМК", 2200);
    else tapc_qol_push_toast(nxt ? "60 FPS Smooth Camera: ON" : "60 FPS Smooth Camera: OFF", 2200);
}

int tapc_qol_get_pad_style(void) {
    int ov = g_pad_style_override.load(std::memory_order_relaxed);
    return (ov >= 0) ? ov : g_pad_style_detected.load(std::memory_order_relaxed);
}

void tapc_qol_cycle_pad_style(void) {
    tapc_qol_init();
    int cur = g_pad_style_override.load(std::memory_order_relaxed);
    int nxt = (cur >= 3) ? -1 : (cur + 1);
    g_pad_style_override.store(nxt, std::memory_order_relaxed);
    save_qol_config();
    static const char* kNames[5] = {"Auto (SDL3)", "PlayStation", "Xbox (A/B/X/Y)", "Nintendo (B/A/X/Y)", "Keyboard (Z/X/C/V)"};
    char buf[96];
    std::snprintf(buf, sizeof(buf), "Controller Icons: %s", kNames[nxt + 1]);
    tapc_qol_push_toast(buf, 2200);
}

void tapc_qol_tick(void) {
    tapc_qol_init();
    ++g_tick_counter;

    // Never touch RAM, SDL, or savestates during FMVs, Title Screen, or Memory Card UI!
    // (Calling SDL_GetGamepads from the CPU thread or saving on Title/FMV causes severe stutter.)
    if (gpu_display_is_depth24() != 0 || tapc::hd_title_is_active()) {
        return;
    }

    // 1. Track heroine Intimacy levels (`0x8005F89A..0x8005F8A0`) — only every 15 frames (4 Hz)
    //    and only after 3 seconds of active gameplay so boot RAM never false-triggers.
    const uint8_t chapter = psx_mod_read_byte(0x8005FA54u);
    const bool in_gameplay = (chapter >= 1u && chapter <= 12u && g_tick_counter > 180u);
    if (in_gameplay && (g_tick_counter % 15u) == 0u) {
        int portrait_girl_idx = -1;
        {
            std::lock_guard<std::mutex> lk(g_qol_mtx);
            for (int g = 0; g < 7; ++g) {
                const uint8_t val = psx_mod_read_byte(0x8005F89Au + static_cast<uint32_t>(g));
                if (val <= 10u) {
                    if (g_intimacy_seeded && val != g_prev_intimacy[g]) {
                        g_last_intimacy_idx = g;
                        g_last_intimacy_delta = static_cast<int>(val) - static_cast<int>(g_prev_intimacy[g]);
                        g_last_intimacy_ms = now_ms();
                        g_intimacy_pulse_flag.store(1, std::memory_order_relaxed);
                        portrait_girl_idx = g;
                    }
                    g_prev_intimacy[g] = val;
                }
            }
            g_intimacy_seeded = true;
        }
        if (portrait_girl_idx >= 0 && portrait_girl_idx < 7) {
            static const char* kGirlIds[7] = {"sodina", "wyna", "kyleen", "nelsha", "muza", "marion", "milene"};
            tapc::hd_portrait_show(kGirlIds[portrait_girl_idx], 5500);
        }
    }

    // 2. No Random Encounters (#5): keep field random-encounter step accumulator low
    if (in_gameplay && g_no_encounters.load(std::memory_order_relaxed) && (g_tick_counter % 8u) == 0u) {
        const uint16_t step_cnt = psx_mod_read_half(0x8005FA2Cu);
        if (step_cnt > 1u && step_cnt < 1000u) {
            psx_mod_write_half(0x8005FA2Cu, 0u);
        }
    }

    // 3. Conflict-free Auto-Save (#7, opt-in via F8) + HD Chapter Card (#2) — checked once per 2s
    if (in_gameplay && (g_tick_counter % 120u) == 0u) {
        const uint64_t t = now_ms();
        const bool chapter_advanced = (g_prev_chapter >= 1u && g_prev_chapter <= 12u && chapter == g_prev_chapter + 1u);
        if (chapter_advanced) {
            const std::string lang = current_lang();
            char ch_buf[64];
            if (lang == "ru") std::snprintf(ch_buf, sizeof(ch_buf), "ГЛАВА %u", chapter);
            else if (lang == "uk") std::snprintf(ch_buf, sizeof(ch_buf), "РОЗДІЛ %u", chapter);
            else std::snprintf(ch_buf, sizeof(ch_buf), "CHAPTER %u", chapter);
            tapc::hd_banner_trigger(tapc::HdBannerKind::ChapterCard, ch_buf, 3600);
        }
        if (g_autosave_enabled.load(std::memory_order_relaxed)) {
            const bool interval_elapsed = (g_last_autosave_ms > 0 && (t - g_last_autosave_ms) >= 180000u);
            if (chapter_advanced || interval_elapsed) {
                const int auto_slot = SAVESTATE_SLOTS - 1;
                if (auto_slot >= 0 && auto_slot != SAVESTATE_QUICK_SLOT) {
                    if (savestate_request_save(auto_slot)) {
                        g_last_autosave_ms = t;
                        tapc_qol_notify_savestate(auto_slot, 1, 1);
                    }
                }
            }
        }
        g_prev_chapter = chapter;
    }
}

void tapc_qol_get_toast(TapcHudToast* out) {
    if (!out) return;
    std::memset(out, 0, sizeof(*out));
    if (!g_toast_active_flag.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> lk(g_qol_mtx);
    if (g_toast_text.empty()) {
        g_toast_active_flag.store(0, std::memory_order_relaxed);
        return;
    }
    const uint64_t t = now_ms();
    if (t >= g_toast_until_ms) {
        g_toast_text.clear();
        g_toast_active_flag.store(0, std::memory_order_relaxed);
        return;
    }
    const uint64_t rem = g_toast_until_ms - t;
    out->active = 1;
    out->alpha = (rem < 400u) ? (static_cast<float>(rem) / 400.0f) : 1.0f;
    std::snprintf(out->text, sizeof(out->text), "%s", g_toast_text.c_str());
}

void tapc_qol_get_intimacy(TapcIntimacySnapshot* out) {
    if (!out) return;
    std::memset(out, 0, sizeof(*out));
    if (!g_intimacy_hud.load(std::memory_order_relaxed) &&
        !g_intimacy_pulse_flag.load(std::memory_order_relaxed)) {
        return;
    }
    const uint8_t chapter = psx_mod_read_byte(0x8005FA54u);
    if (chapter < 1u || chapter > 12u || gpu_display_is_depth24() != 0) return;

    std::lock_guard<std::mutex> lk(g_qol_mtx);
    const uint64_t t = now_ms();
    const bool recent_delta = (g_last_intimacy_idx >= 0 && t >= g_last_intimacy_ms && (t - g_last_intimacy_ms) < 4000u);
    if (!recent_delta) {
        g_intimacy_pulse_flag.store(0, std::memory_order_relaxed);
    }
    if (!g_intimacy_hud.load(std::memory_order_relaxed) && !recent_delta) return;

    out->visible = 1;
    std::memcpy(out->levels, g_prev_intimacy, 7);
    out->last_changed_idx = recent_delta ? g_last_intimacy_idx : -1;
    out->last_delta = recent_delta ? g_last_intimacy_delta : 0;
    if (recent_delta) {
        const uint64_t age = t - g_last_intimacy_ms;
        out->delta_alpha = (age > 3000u) ? (1.0f - static_cast<float>(age - 3000u) / 1000.0f) : 1.0f;
    }
}

void tapc_qol_get_minimap(TapcMinimapSnapshot* out) {
    if (!out) return;
    std::memset(out, 0, sizeof(*out));
    if (!g_minimap_enabled.load(std::memory_order_relaxed)) return;
    const uint8_t chapter = psx_mod_read_byte(0x8005FA54u);
    if (chapter < 1u || chapter > 15u || gpu_display_is_depth24() != 0) return;

    out->visible = 1;
    out->chapter = chapter;
    // Read Meis live field coordinates (signed 16/32-bit in Thousand Arms field actor struct)
    const int32_t px = static_cast<int32_t>(static_cast<int16_t>(psx_mod_read_half(0x8005F880u)));
    const int32_t pz = static_cast<int32_t>(static_cast<int16_t>(psx_mod_read_half(0x8005F884u)));
    const int16_t yaw_i = static_cast<int16_t>(psx_mod_read_half(0x8005F888u));
    out->player_x = static_cast<float>(px);
    out->player_z = static_cast<float>(pz);
    out->cam_yaw_rad = static_cast<float>(yaw_i) * (6.2831853f / 4096.0f);
    out->in_worldmap = (psx_mod_read_word(0x8005FA50u) == 0u) ? 1 : 0;
}

} // extern "C"
