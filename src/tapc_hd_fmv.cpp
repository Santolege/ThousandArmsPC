#include "tapc_hd_fmv.h"
#include "tapc_qol.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

namespace fs = std::filesystem;

static std::string extract_stem_upper(const char* psx_path) {
    if (!psx_path || !psx_path[0]) return {};
    std::string s(psx_path);
    size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    size_t dot = s.find_last_of('.');
    if (dot != std::string::npos) s = s.substr(0, dot);
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

static fs::path find_movies_hd_dir() {
    std::vector<fs::path> roots;
#ifdef _WIN32
    wchar_t exe_buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        fs::path d = fs::path(exe_buf).parent_path();
        roots.push_back(d);
        roots.push_back(d.parent_path());
    }
#endif
    std::error_code ec;
    roots.push_back(fs::current_path(ec));
    for (const auto& r : roots) {
        if (r.empty()) continue;
        fs::path cand = r / "movies_hd";
        if (fs::is_directory(cand, ec)) return cand;
    }
    return {};
}

static fs::path find_hd_movie_file(const fs::path& dir, const std::string& stem, int prefer_jp) {
    if (dir.empty() || stem.empty()) return {};
    std::error_code ec;
    std::vector<std::string> names;
    if (prefer_jp) {
        names.push_back(stem + "_jp.mp4");
        names.push_back(stem + "_jp.mkv");
        names.push_back(stem + "_jp.webm");
    }
    names.push_back(stem + ".mp4");
    names.push_back(stem + ".mkv");
    names.push_back(stem + ".webm");
    for (const auto& n : names) {
        fs::path p = dir / n;
        if (fs::is_regular_file(p, ec)) return p;
    }
    return {};
}

static uint64_t g_last_fmv_trigger_ms = 0;
static std::string g_last_fmv_stem;

static uint64_t now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace

static bool g_movies_dir_scanned = false;
static bool g_movies_dir_has_files = false;
static fs::path g_movies_dir_cached;

static bool ensure_movies_dir_cached() {
    if (g_movies_dir_scanned) return g_movies_dir_has_files;
    g_movies_dir_scanned = true;
    g_movies_dir_cached = find_movies_hd_dir();
    if (g_movies_dir_cached.empty()) return false;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(g_movies_dir_cached, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        for (char& c : ext) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (ext == ".mp4" || ext == ".mkv" || ext == ".webm") {
            g_movies_dir_has_files = true;
            break;
        }
    }
    return g_movies_dir_has_files;
}

extern "C" int tapc_hd_fmv_try_play(const char* psx_str_path, int prefer_jp) {
    // Zero-overhead fast path when user has not placed any HD videos in movies_hd/
    if (!ensure_movies_dir_cached()) return 0;

    const std::string stem = extract_stem_upper(psx_str_path);
    if (stem.empty()) return 0;

    // Debounce repeated sector-0 reads of the same cutscene within 6 seconds
    const uint64_t t = now_ms();
    if (stem == g_last_fmv_stem && t >= g_last_fmv_trigger_ms && (t - g_last_fmv_trigger_ms) < 6000u) {
        return 0;
    }

    const fs::path& dir = g_movies_dir_cached;
    const fs::path movie = find_hd_movie_file(dir, stem, prefer_jp);
    if (movie.empty()) return 0;

    g_last_fmv_stem = stem;
    g_last_fmv_trigger_ms = t;

#ifdef _WIN32
    // Prefer bundled or PATH ffplay.exe for clean borderless/fullscreen HD playback
    // (auto-exits at end of video; Escape/Q/Click skips cleanly).
    std::wstring args = L"-autoexit -fs -noborder -loglevel quiet \"" + movie.wstring() + L"\"";
    fs::path local_ffplay = dir / "ffplay.exe";
    std::error_code ec;
    const wchar_t* player = fs::is_regular_file(local_ffplay, ec) ? local_ffplay.c_str() : L"ffplay.exe";
    HINSTANCE h = ShellExecuteW(nullptr, L"open", player, args.c_str(), dir.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(h) > 32) {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "HD Movie: %s", movie.filename().string().c_str());
        tapc_qol_push_toast(msg, 2500);
        return 1;
    }
#endif
    return 0;
}
