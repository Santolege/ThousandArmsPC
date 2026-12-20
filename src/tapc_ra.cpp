/*
 * Thousand Arms PC — RetroAchievements Live Sync & Offline Trophy Migration
 * =========================================================================
 *  - Official RetroAchievements dorequest.php protocol (Game ID: 11372)
 *  - Native Windows WinHTTP HTTPS client (no external dependencies)
 *  - Non-blocking background sync worker thread
 *  - Two-way sync on login & "Sync Now":
 *      1. Imports any legacy offline `saves/*.trophies.json` files.
 *      2. Merges cloud unlocks from RetroAchievements into `saves/trophies.json`.
 *      3. Automatically transfers (migrates) all offline-earned local trophies
 *         not yet unlocked on the RA account via `awardachievement`.
 *  - Live submission of every trophy unlocked during gameplay.
 *  - Automatically enforces Softcore mode if any cheats are active.
 */

#include "tapc_ra.h"
#include "tapc_trophies_cheats.h"
#include "text_xlate.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <winhttp.h>
#elif defined(__ANDROID__)
#  include "tapc_android_bridge.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;

static constexpr uint32_t kRaGameId = 11372u; // Thousand Arms (USA) on RetroAchievements
static constexpr const char* kRcheevosVer = "11.6.0";

// ============================================================================
// Minimal RFC 1321 MD5 (for official rcheevos awardachievement `v=` signature)
// ============================================================================
struct Md5Ctx {
    uint32_t s[4];
    uint64_t count;
    uint8_t  buf[64];
};

static inline uint32_t rotl32(uint32_t x, uint32_t n) {
    return (x << n) | (x >> (32u - n));
}

static void md5_transform(uint32_t state[4], const uint8_t block[64]) {
    static const uint32_t K[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
    };
    static const uint32_t S[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    uint32_t M[16];
    for (int i = 0; i < 16; ++i) {
        M[i] = static_cast<uint32_t>(block[i * 4]) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 8) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 3]) << 24);
    }
    uint32_t A = state[0], B = state[1], C = state[2], D = state[3];
    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t F = 0, g = 0;
        if (i < 16)      { F = (B & C) | ((~B) & D); g = i; }
        else if (i < 32) { F = (D & B) | ((~D) & C); g = (5 * i + 1) & 15; }
        else if (i < 48) { F = B ^ C ^ D;            g = (3 * i + 5) & 15; }
        else             { F = C ^ (B | (~D));       g = (7 * i) & 15; }
        F = F + A + K[i] + M[g];
        A = D;
        D = C;
        C = B;
        B = B + rotl32(F, S[i]);
    }
    state[0] += A;
    state[1] += B;
    state[2] += C;
    state[3] += D;
}

static std::string md5_hex(const std::string& input) {
    Md5Ctx ctx{};
    ctx.s[0] = 0x67452301u;
    ctx.s[1] = 0xefcdab89u;
    ctx.s[2] = 0x98badcfeu;
    ctx.s[3] = 0x10325476u;
    ctx.count = 0;

    const uint8_t* data = reinterpret_cast<const uint8_t*>(input.data());
    size_t len = input.size();
    size_t idx = 0;
    ctx.count = static_cast<uint64_t>(len) * 8ull;
    while (len - idx >= 64) {
        md5_transform(ctx.s, data + idx);
        idx += 64;
    }
    uint8_t tail[128] = {};
    const size_t rem = len - idx;
    if (rem > 0) std::memcpy(tail, data + idx, rem);
    tail[rem] = 0x80u;
    const size_t pad_len = (rem < 56) ? 64 : 128;
    for (int i = 0; i < 8; ++i) {
        tail[pad_len - 8 + i] = static_cast<uint8_t>((ctx.count >> (i * 8)) & 0xFFu);
    }
    md5_transform(ctx.s, tail);
    if (pad_len == 128) md5_transform(ctx.s, tail + 64);

    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (int i = 0; i < 4; ++i) {
        for (int b = 0; b < 4; ++b) {
            uint8_t v = static_cast<uint8_t>((ctx.s[i] >> (b * 8)) & 0xFFu);
            out.push_back(kHex[(v >> 4) & 0xF]);
            out.push_back(kHex[v & 0xF]);
        }
    }
    return out;
}

// ============================================================================
// URL Encoding & Lightweight JSON Extraction Helpers
// ============================================================================
static std::string url_encode(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

static bool json_get_bool(const std::string& json, const char* key, bool def_val = false) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return def_val;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return def_val;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (json.compare(pos, 4, "true") == 0) return true;
    if (json.compare(pos, 5, "false") == 0) return false;
    return def_val;
}

static int json_get_int(const std::string& json, const char* key, int def_val = 0) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return def_val;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return def_val;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    return std::atoi(json.c_str() + pos);
}

static std::string json_get_string(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != '"') return {};
    ++pos;
    std::string out;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            ++pos;
            out.push_back(json[pos]);
        } else {
            out.push_back(json[pos]);
        }
        ++pos;
    }
    return out;
}

static std::string format_unix_timestamp(int64_t ts) {
    if (ts <= 0) return "Unlocked";
    std::time_t tt = static_cast<std::time_t>(ts);
    std::tm tm_val{};
#if defined(_WIN32)
    localtime_s(&tm_val, &tt);
#else
    localtime_r(&tt, &tm_val);
#endif
    char buf[32] = {};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return std::string(buf);
}

// Parse `"Unlocks":[{"ID":625103,"When":1700000000},...]` arrays from startsession response
static void parse_unlocks_array(const std::string& json, const char* arr_key,
                                std::vector<std::pair<uint32_t, int64_t>>& out) {
    std::string needle = std::string("\"") + arr_key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return;
    size_t lb = json.find('[', pos + needle.size());
    if (lb == std::string::npos) return;
    size_t rb = json.find(']', lb);
    if (rb == std::string::npos) return;

    size_t p = lb + 1;
    while (p < rb) {
        size_t ob = json.find('{', p);
        if (ob == std::string::npos || ob >= rb) break;
        size_t cb = json.find('}', ob);
        if (cb == std::string::npos || cb > rb) break;
        std::string obj = json.substr(ob, cb - ob + 1);
        uint32_t id = static_cast<uint32_t>(json_get_int(obj, "ID", 0));
        int64_t when = static_cast<int64_t>(std::strtoll(
            [&]() -> std::string {
                size_t wp = obj.find("\"When\"");
                if (wp == std::string::npos) return "0";
                wp = obj.find(':', wp);
                if (wp == std::string::npos) return "0";
                return obj.substr(wp + 1);
            }().c_str(), nullptr, 10));
        if (id > 0) {
            out.emplace_back(id, when);
        }
        p = cb + 1;
    }
}

// ============================================================================
// Native Windows WinHTTP HTTPS POST to retroachievements.org/dorequest.php
// ============================================================================
static bool ra_http_post(const std::string& form_body, std::string& out_response, std::string& out_err) {
#if defined(_WIN32)
    out_response.clear();
    out_err.clear();

    HINTERNET hSession = WinHttpOpen(
        L"ThousandArmsPC/1.3.0 (rcheevos/11.6.0)",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        out_err = "WinHttpOpen failed";
        return false;
    }

    WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 15000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"retroachievements.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        out_err = "Connection failed";
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"POST",
        L"/dorequest.php",
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        out_err = "Request creation failed";
        return false;
    }

    const wchar_t* headers = L"Content-Type: application/x-www-form-urlencoded\r\n";
    BOOL sent = WinHttpSendRequest(
        hRequest,
        headers,
        static_cast<DWORD>(-1L),
        const_cast<char*>(form_body.data()),
        static_cast<DWORD>(form_body.size()),
        static_cast<DWORD>(form_body.size()),
        0);

    if (!sent || !WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        char ebuf[64];
        std::snprintf(ebuf, sizeof(ebuf), "Network error (%lu)", static_cast<unsigned long>(err));
        out_err = ebuf;
        return false;
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX);

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD read_bytes = 0;
        if (!WinHttpReadData(hRequest, &chunk[0], avail, &read_bytes) || read_bytes == 0) break;
        out_response.append(chunk.data(), read_bytes);
        if (out_response.size() > 2 * 1024 * 1024) break;
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (status_code < 200 || status_code >= 300) {
        char ebuf[64];
        std::snprintf(ebuf, sizeof(ebuf), "HTTP %lu", static_cast<unsigned long>(status_code));
        out_err = ebuf;
        return false;
    }
    return true;
#elif defined(__ANDROID__)
    out_response.clear();
    out_err.clear();
    std::vector<char> buf(512 * 1024, '\0');
    int ok = tapc_android_http_post("https://retroachievements.org/dorequest.php",
                                    form_body.c_str(), buf.data(), static_cast<int>(buf.size()));
    if (!ok || buf[0] == '\0') {
        out_err = "Network error (check internet connection)";
        return false;
    }
    out_response.assign(buf.data());
    return true;
#else
    (void)form_body;
    out_response.clear();
    out_err = "WinHTTP only available on Windows";
    return false;
#endif
}

// ============================================================================
// Persistent Config (`ra_config.toml`) & Background Sync State
// ============================================================================
static fs::path resolve_app_dir() {
#ifdef __ANDROID__
    const char* abase = tapc_android_get_base_dir();
    if (abase && *abase) return fs::path(abase);
#endif
    const char* proj = text_xlate_project_root();
    std::error_code ec;
    if (proj && *proj && fs::is_directory(proj, ec)) return fs::path(proj);
    const char* base = SDL_GetBasePath();
    if (base && *base) return fs::path(base);
    return fs::current_path(ec);
}

static fs::path ra_config_path() {
    return resolve_app_dir() / "ra_config.toml";
}

enum class TaskKind {
    LoginPassword,
    LoginToken,
    SyncAll,
    AwardOne,
    Ping,
};

struct RaTask {
    TaskKind    kind;
    std::string user;
    std::string pass;
    uint32_t    ra_id = 0;
};

static std::mutex              g_ra_mtx;
static std::condition_variable g_ra_cv;
static std::deque<RaTask>      g_queue;
static std::thread             g_worker;
static bool                    g_initialized = false;
static bool                    g_stop_worker = false;

static int         g_state = TAPC_RA_OFFLINE;
static std::string g_username;
static std::string g_token;
static int         g_score = 0;
static int         g_softcore_score = 0;
static bool        g_hardcore = false;
static int         g_migrated_count = 0;
static int         g_pending_count = 0;
static std::string g_status_msg;
static std::set<uint32_t> g_cloud_unlocked;
static uint32_t    g_ping_ticks = 0;

static void save_config_locked() {
    fs::path p = ra_config_path();
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "# Thousand Arms PC — RetroAchievements Session Config\n";
    out << "[retroachievements]\n";
    out << "username = \"" << g_username << "\"\n";
    out << "token = \"" << g_token << "\"\n";
    out << "hardcore = " << (g_hardcore ? "true" : "false") << "\n";
}

static void load_config_locked() {
    fs::path p = ra_config_path();
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return;
    std::ifstream in(p);
    std::string line;
    auto trim = [](std::string& s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    };
    auto unquote = [](std::string s) {
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') return s.substr(1, s.size() - 2);
        return s;
    };
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        trim(k);
        trim(v);
        if (k == "username") g_username = unquote(v);
        else if (k == "token") g_token = unquote(v);
        else if (k == "hardcore") g_hardcore = (v == "true" || v == "1");
    }
}

static bool effective_hardcore_locked() {
    if (!g_hardcore) return false;
    if (tapc_cheats_any_enabled()) return false;
    return true;
}

static bool do_award_single(const std::string& user, const std::string& token,
                            uint32_t ra_id, bool hc,
                            int& out_score, int& out_softcore, std::string& out_err) {
    const int hc_i = hc ? 1 : 0;
    std::string sig_in = std::to_string(ra_id) + user + std::to_string(hc_i);
    std::string sig = md5_hex(sig_in);

    std::string body = "r=awardachievement"
                       "&u=" + url_encode(user) +
                       "&t=" + url_encode(token) +
                       "&a=" + std::to_string(ra_id) +
                       "&h=" + std::to_string(hc_i) +
                       "&v=" + sig;

    std::string resp;
    if (!ra_http_post(body, resp, out_err)) {
        return false;
    }

    const bool ok = json_get_bool(resp, "Success", false);
    const std::string err = json_get_string(resp, "Error");
    if (ok || err.find("already") != std::string::npos) {
        int sc = json_get_int(resp, "Score", -1);
        int ssc = json_get_int(resp, "SoftcoreScore", -1);
        if (sc >= 0) out_score = sc;
        if (ssc >= 0) out_softcore = ssc;
        return true;
    }
    out_err = err.empty() ? "Award rejected" : err;
    return false;
}

static void do_start_session_and_two_way_sync(const std::string& user, const std::string& token, bool hc) {
    // 1. Import any legacy per-memcard offline trophy files first so nothing is ever lost
    tapc_trophies_import_legacy_files();

    // 2. Call startsession for Thousand Arms (USA) #11372
    std::string body = "r=startsession"
                       "&u=" + url_encode(user) +
                       "&t=" + url_encode(token) +
                       "&g=" + std::to_string(kRaGameId) +
                       "&h=" + std::to_string(hc ? 1 : 0) +
                       "&l=" + std::string(kRcheevosVer);

    std::string resp, err;
    if (!ra_http_post(body, resp, err)) {
        std::lock_guard<std::mutex> lk(g_ra_mtx);
        g_state = TAPC_RA_ERROR;
        g_status_msg = err;
        g_pending_count = 0;
        return;
    }

    if (!json_get_bool(resp, "Success", false)) {
        std::string api_err = json_get_string(resp, "Error");
        std::lock_guard<std::mutex> lk(g_ra_mtx);
        g_state = TAPC_RA_ERROR;
        g_status_msg = api_err.empty() ? "Session start failed" : api_err;
        g_pending_count = 0;
        return;
    }

    // 3. Parse Cloud Unlocks -> merge into local saves/trophies.json
    std::vector<std::pair<uint32_t, int64_t>> cloud_list;
    parse_unlocks_array(resp, "Unlocks", cloud_list);
    parse_unlocks_array(resp, "HardcoreUnlocks", cloud_list);

    std::set<uint32_t> cloud_set;
    int merged_from_cloud = 0;
    for (const auto& kv : cloud_list) {
        cloud_set.insert(kv.first);
        std::string dstr = format_unix_timestamp(kv.second);
        if (tapc_trophies_merge_from_ra(kv.first, dstr.c_str())) {
            ++merged_from_cloud;
        }
    }

    // 4. Offline -> Cloud Migration: find all locally unlocked trophies not yet in RA account
    uint32_t local_ids[256] = {};
    const int local_cnt = tapc_trophies_collect_unlocked_ra_ids(local_ids, 256);
    std::vector<uint32_t> to_migrate;
    for (int i = 0; i < local_cnt; ++i) {
        if (cloud_set.find(local_ids[i]) == cloud_set.end()) {
            to_migrate.push_back(local_ids[i]);
        }
    }

    {
        std::lock_guard<std::mutex> lk(g_ra_mtx);
        g_cloud_unlocked = cloud_set;
        g_pending_count = static_cast<int>(to_migrate.size());
        g_migrated_count = 0;
        if (!to_migrate.empty()) {
            g_status_msg = "Migrating offline trophies...";
        }
    }

    int migrated_ok = 0;
    for (size_t i = 0; i < to_migrate.size(); ++i) {
        {
            std::lock_guard<std::mutex> lk(g_ra_mtx);
            if (g_stop_worker || g_token.empty()) return;
        }
        int sc = -1, ssc = -1;
        std::string aerr;
        // Migrate offline trophies in Softcore mode (h=0) to comply with RA rules
        // when transferring previously earned offline unlocks.
        if (do_award_single(user, token, to_migrate[i], false, sc, ssc, aerr)) {
            ++migrated_ok;
            std::lock_guard<std::mutex> lk(g_ra_mtx);
            g_cloud_unlocked.insert(to_migrate[i]);
            if (sc >= 0) g_score = sc;
            if (ssc >= 0) g_softcore_score = ssc;
            g_migrated_count = migrated_ok;
            g_pending_count = static_cast<int>(to_migrate.size() - 1 - i);
        } else {
            std::lock_guard<std::mutex> lk(g_ra_mtx);
            g_pending_count = static_cast<int>(to_migrate.size() - 1 - i);
        }
        if (i + 1 < to_migrate.size()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }

    std::lock_guard<std::mutex> lk(g_ra_mtx);
    if (g_token.empty()) return; // logged out mid-sync
    g_state = TAPC_RA_CONNECTED;
    g_pending_count = 0;
    g_migrated_count = migrated_ok;
    if (migrated_ok > 0) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Synced (%d offline transferred)", migrated_ok);
        g_status_msg = buf;
    } else if (merged_from_cloud > 0) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Synced (+%d from RA)", merged_from_cloud);
        g_status_msg = buf;
    } else {
        g_status_msg = "Synced";
    }
}

static void worker_loop() {
    for (;;) {
        RaTask task{};
        {
            std::unique_lock<std::mutex> lk(g_ra_mtx);
            g_ra_cv.wait(lk, [] { return g_stop_worker || !g_queue.empty(); });
            if (g_stop_worker) return;
            task = std::move(g_queue.front());
            g_queue.pop_front();
        }

        if (task.kind == TaskKind::LoginPassword || task.kind == TaskKind::LoginToken) {
            std::string body = "r=login2&u=" + url_encode(task.user);
            if (task.kind == TaskKind::LoginPassword) {
                body += "&p=" + url_encode(task.pass);
            } else {
                body += "&t=" + url_encode(task.pass);
            }

            std::string resp, err;
            if (!ra_http_post(body, resp, err)) {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                g_state = TAPC_RA_ERROR;
                g_status_msg = err;
                continue;
            }

            if (!json_get_bool(resp, "Success", false)) {
                std::string api_err = json_get_string(resp, "Error");
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                g_state = TAPC_RA_ERROR;
                g_status_msg = api_err.empty() ? "Invalid credentials" : api_err;
                if (task.kind == TaskKind::LoginToken) {
                    g_token.clear();
                    save_config_locked();
                }
                continue;
            }

            std::string canonical_user = json_get_string(resp, "User");
            std::string new_token = json_get_string(resp, "Token");
            int sc = json_get_int(resp, "Score", 0);
            int ssc = json_get_int(resp, "SoftcoreScore", 0);
            bool hc = false;
            {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                g_username = canonical_user.empty() ? task.user : canonical_user;
                g_token = new_token;
                g_score = sc;
                g_softcore_score = ssc;
                hc = effective_hardcore_locked();
                save_config_locked();
                g_status_msg = "Syncing trophies...";
            }
            do_start_session_and_two_way_sync(
                canonical_user.empty() ? task.user : canonical_user, new_token, hc);
        } else if (task.kind == TaskKind::SyncAll) {
            std::string u, tok;
            bool hc = false;
            {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                if (g_username.empty() || g_token.empty()) continue;
                u = g_username;
                tok = g_token;
                hc = effective_hardcore_locked();
                g_state = TAPC_RA_SYNCING;
                g_status_msg = "Syncing trophies...";
            }
            do_start_session_and_two_way_sync(u, tok, hc);
        } else if (task.kind == TaskKind::AwardOne) {
            std::string u, tok;
            bool hc = false;
            {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                if (g_state != TAPC_RA_CONNECTED || g_username.empty() || g_token.empty()) continue;
                if (g_cloud_unlocked.find(task.ra_id) != g_cloud_unlocked.end()) continue;
                u = g_username;
                tok = g_token;
                hc = effective_hardcore_locked();
            }
            int sc = -1, ssc = -1;
            std::string aerr;
            if (do_award_single(u, tok, task.ra_id, hc, sc, ssc, aerr)) {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                g_cloud_unlocked.insert(task.ra_id);
                if (sc >= 0) g_score = sc;
                if (ssc >= 0) g_softcore_score = ssc;
            }
        } else if (task.kind == TaskKind::Ping) {
            std::string u, tok;
            {
                std::lock_guard<std::mutex> lk(g_ra_mtx);
                if (g_state != TAPC_RA_CONNECTED || g_username.empty() || g_token.empty()) continue;
                u = g_username;
                tok = g_token;
            }
            std::string body = "r=ping&u=" + url_encode(u) +
                               "&t=" + url_encode(tok) +
                               "&g=" + std::to_string(kRaGameId) +
                               "&m=" + url_encode("Playing Thousand Arms PC");
            std::string resp, err;
            ra_http_post(body, resp, err);
        }
    }
}

static void ensure_worker_started_locked() {
    if (g_initialized) return;
    g_initialized = true;
    g_stop_worker = false;
    load_config_locked();
    g_worker = std::thread(worker_loop);
    if (!g_username.empty() && !g_token.empty()) {
        g_state = TAPC_RA_SYNCING;
        g_status_msg = "Connecting...";
        g_queue.push_back(RaTask{TaskKind::LoginToken, g_username, g_token, 0});
        g_ra_cv.notify_one();
    }
}

} // namespace

extern "C" {

void tapc_ra_init(void) {
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
}

void tapc_ra_shutdown(void) {
    {
        std::lock_guard<std::mutex> lk(g_ra_mtx);
        if (!g_initialized) return;
        g_stop_worker = true;
        g_queue.clear();
    }
    g_ra_cv.notify_all();
    if (g_worker.joinable()) g_worker.join();
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    g_initialized = false;
}

void tapc_ra_login(const char* username, const char* password, int hardcore) {
    if (!username || !*username || !password || !*password) return;
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
    g_hardcore = (hardcore != 0);
    g_state = TAPC_RA_SYNCING;
    g_status_msg = "Signing in...";
    g_migrated_count = 0;
    g_pending_count = 0;
    g_queue.push_back(RaTask{TaskKind::LoginPassword, username, password, 0});
    g_ra_cv.notify_one();
}

void tapc_ra_logout(void) {
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    g_queue.clear();
    g_state = TAPC_RA_OFFLINE;
    g_token.clear();
    g_score = 0;
    g_softcore_score = 0;
    g_migrated_count = 0;
    g_pending_count = 0;
    g_cloud_unlocked.clear();
    g_status_msg = "Signed out";
    save_config_locked();
}

void tapc_ra_sync_now(void) {
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
    if (g_username.empty() || g_token.empty()) return;
    g_state = TAPC_RA_SYNCING;
    g_status_msg = "Syncing...";
    g_queue.push_back(RaTask{TaskKind::SyncAll, g_username, g_token, 0});
    g_ra_cv.notify_one();
}

void tapc_ra_set_hardcore(int hardcore) {
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
    g_hardcore = (hardcore != 0);
    save_config_locked();
}

void tapc_ra_notify_unlock(uint32_t ra_id) {
    if (ra_id == 0) return;
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
    if (g_state != TAPC_RA_CONNECTED && g_state != TAPC_RA_SYNCING) return;
    g_queue.push_back(RaTask{TaskKind::AwardOne, "", "", ra_id});
    g_ra_cv.notify_one();
}

void tapc_ra_tick(void) {
    ++g_ping_ticks;
    // Send RA heartbeat ping roughly every 2 minutes (7200 VBlanks at 60Hz)
    if (g_ping_ticks % 7200u == 3600u) {
        std::lock_guard<std::mutex> lk(g_ra_mtx);
        if (g_initialized && g_state == TAPC_RA_CONNECTED && g_queue.empty()) {
            g_queue.push_back(RaTask{TaskKind::Ping, "", "", 0});
            g_ra_cv.notify_one();
        }
    }
}

void tapc_ra_get_status(int* out_state,
                        char* out_user, int user_cap,
                        int* out_score,
                        int* out_softcore_score,
                        int* out_hardcore,
                        int* out_migrated,
                        int* out_pending,
                        char* out_msg, int msg_cap) {
    std::lock_guard<std::mutex> lk(g_ra_mtx);
    ensure_worker_started_locked();
    if (out_state) *out_state = g_state;
    if (out_user && user_cap > 0) {
        std::snprintf(out_user, static_cast<size_t>(user_cap), "%s", g_username.c_str());
    }
    if (out_score) *out_score = g_score;
    if (out_softcore_score) *out_softcore_score = g_softcore_score;
    if (out_hardcore) *out_hardcore = effective_hardcore_locked() ? 1 : 0;
    if (out_migrated) *out_migrated = g_migrated_count;
    if (out_pending) *out_pending = g_pending_count;
    if (out_msg && msg_cap > 0) {
        std::snprintf(out_msg, static_cast<size_t>(msg_cap), "%s", g_status_msg.c_str());
    }
}

} // extern "C"
