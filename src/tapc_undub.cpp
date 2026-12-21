/*
 * tapc_undub.cpp — Runtime Dual-Audio (English / Japanese Voice) Engine
 * =====================================================================
 * Transparently redirects Thousand Arms voice assets (.VAG streams inside
 * .STM archives + MOVIE/S00..S10.STR anime cutscenes) to the user's legally
 * dumped Japanese Disc 1 (SLPS_017.80) / Disc 2 (SLPS_017.81) images whenever
 * Voice Language is set to Japanese ("ja").
 *
 * Zero copyrighted data is embedded; toggling between English and Japanese is
 * non-destructive and instant.
 */

#include "tapc_undub.h"
#include "tapc_hd_fmv.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;

extern "C" {
typedef int (*psx_cdrom_sector_override_fn)(uint32_t lba, uint8_t* raw_2352_out);
typedef void (*psx_cdrom_disc_mount_fn)(const char* iso_path);
void cdrom_set_sector_override(psx_cdrom_sector_override_fn fn);
void cdrom_set_disc_mount_cb(psx_cdrom_disc_mount_fn fn);
}

namespace {

constexpr uint32_t kSectorRaw = 2352u;
constexpr uint32_t kMode2UserOff = 24u;
constexpr uint32_t kStCdHdrBytes = 32u;
constexpr uint32_t kStCdPayload = 2016u;

/* Valid PS1 BCD MSF virtual LBA space (75:35:00 .. 97:48:00), well past US disc end (~276,000). */
constexpr uint32_t kVirtMainBase = 340000u; /* DATA/MAIN.STM pinned */
constexpr uint32_t kVirtBtBase   = 341000u; /* DATA/BT.STM pinned (~33,000 sectors) */
constexpr uint32_t kVirtRollBase = 380000u; /* Rolling area/date/mini window (60,000 sectors) */
constexpr uint32_t kVirtRollEnd  = 440000u;

struct IsoEntry {
    uint32_t lba = 0;
    uint32_t size = 0;
};

struct StrMap {
    uint32_t us_lba = 0;
    uint32_t us_secs = 0;
    uint32_t jp_lba = 0;
    uint32_t jp_secs = 0;
    std::string name;
};

struct VagExtent {
    uint32_t virt_start = 0;
    uint32_t virt_end = 0;
    uint32_t jp_lba = 0;
    bool     silent = false;
};

struct StmArchive {
    std::string name;
    uint32_t us_lba = 0;
    uint32_t us_toc_secs = 0;
    uint32_t jp_lba = 0;
    uint32_t jp_toc_secs = 0;
    bool pinned_main = false;
    bool pinned_bt = false;

    /* Lazily populated when active */
    bool active = false;
    uint32_t alloc_start = 0;
    uint32_t alloc_end = 0;
    std::vector<std::array<uint8_t, kSectorRaw>> patched_toc_raw;
    std::vector<VagExtent> extents;
};

std::atomic<bool> g_voice_ja{false};
std::mutex g_mtx;
bool g_config_loaded = false;
bool g_initialized = false;

fs::path g_jp_bin_d1;
fs::path g_jp_bin_d2;
fs::path g_last_hint_dir;

int g_active_disc = 0; /* 1 or 2 */
std::ifstream g_us_fp;
std::ifstream g_jp_fp;
std::vector<StrMap> g_str_maps;
std::vector<StmArchive> g_stms;
uint32_t g_roll_cursor = kVirtRollBase;

static uint32_t rd_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static void wr_u32_le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

static void patch_raw_msf(uint8_t* raw, uint32_t lba) {
    const uint32_t abs_f = lba + 150u;
    const uint32_t m = abs_f / 4500u;
    const uint32_t s = (abs_f / 75u) % 60u;
    const uint32_t f = abs_f % 75u;
    raw[12] = static_cast<uint8_t>(((m / 10u) << 4) | (m % 10u));
    raw[13] = static_cast<uint8_t>(((s / 10u) << 4) | (s % 10u));
    raw[14] = static_cast<uint8_t>(((f / 10u) << 4) | (f % 10u));
}

static fs::path resolve_app_dir() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, buf, MAX_PATH) > 0) {
        return fs::path(buf).parent_path();
    }
#endif
    return fs::current_path();
}

static fs::path voice_config_path() {
    return resolve_app_dir() / "voice_config.toml";
}

static std::string to_upper_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

static bool ends_with_ci(const std::string& s, const char* suffix) {
    const size_t slen = std::strlen(suffix);
    if (s.size() < slen) return false;
    for (size_t i = 0; i < slen; ++i) {
        if (std::toupper(static_cast<unsigned char>(s[s.size() - slen + i])) !=
            std::toupper(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

static fs::path resolve_bin_from_cue_or_bin(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return {};
    const std::string ext = to_upper_ascii(p.extension().string());
    if (ext == ".BIN" || ext == ".IMG" || ext == ".ISO") return p;
    if (ext != ".CUE") return {};

    std::ifstream in(p);
    if (!in) return {};
    std::string line;
    while (std::getline(in, line)) {
        const std::string up = to_upper_ascii(line);
        if (up.find("FILE") == std::string::npos || up.find("BINARY") == std::string::npos) continue;
        const size_t q1 = line.find('"');
        if (q1 == std::string::npos) continue;
        const size_t q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 <= q1 + 1) continue;
        const std::string fname = line.substr(q1 + 1, q2 - q1 - 1);
        fs::path cand = p.parent_path() / fs::u8path(fname);
        if (fs::is_regular_file(cand, ec)) return cand;
    }
    return {};
}

static bool read_raw_sector(std::ifstream& fp, uint32_t lba, uint8_t* out_2352) {
    fp.clear();
    fp.seekg(static_cast<std::streamoff>(lba) * static_cast<std::streamoff>(kSectorRaw), std::ios::beg);
    fp.read(reinterpret_cast<char*>(out_2352), kSectorRaw);
    return fp.gcount() == static_cast<std::streamsize>(kSectorRaw);
}

static bool read_user_sector(std::ifstream& fp, uint32_t lba, uint8_t* out_2048) {
    uint8_t raw[kSectorRaw];
    if (!read_raw_sector(fp, lba, raw)) return false;
    std::memcpy(out_2048, raw + kMode2UserOff, 2048u);
    return true;
}

static bool parse_iso9660_files(std::ifstream& fp, std::unordered_map<std::string, IsoEntry>& out) {
    out.clear();
    uint8_t pvd[2048];
    if (!read_user_sector(fp, 16u, pvd)) return false;
    if (std::memcmp(pvd + 1, "CD001", 5) != 0) return false;
    const uint32_t root_lba = rd_u32_le(pvd + 156 + 2);
    const uint32_t root_len = rd_u32_le(pvd + 156 + 10);

    struct DirJob { uint32_t lba; uint32_t len; std::string prefix; };
    std::vector<DirJob> stack;
    stack.push_back({root_lba, root_len, ""});

    while (!stack.empty()) {
        DirJob job = std::move(stack.back());
        stack.pop_back();
        const uint32_t n_sec = (job.len + 2047u) / 2048u;
        if (n_sec == 0 || n_sec > 64u) continue;
        std::vector<uint8_t> buf(n_sec * 2048u);
        for (uint32_t s = 0; s < n_sec; ++s) {
            if (!read_user_sector(fp, job.lba + s, buf.data() + s * 2048u)) return false;
        }
        size_t pos = 0;
        while (pos < buf.size()) {
            const uint8_t rlen = buf[pos];
            if (rlen == 0) {
                pos = ((pos / 2048u) + 1u) * 2048u;
                continue;
            }
            if (pos + 33u > buf.size()) break;
            const uint32_t elba = rd_u32_le(buf.data() + pos + 2);
            const uint32_t elen = rd_u32_le(buf.data() + pos + 10);
            const uint8_t flags = buf[pos + 25];
            const uint8_t nlen = buf[pos + 32];
            if (pos + 33u + nlen > buf.size()) break;
            std::string name(reinterpret_cast<const char*>(buf.data() + pos + 33), nlen);
            if (!(nlen == 1 && (name[0] == '\x00' || name[0] == '\x01'))) {
                const size_t semi = name.find(';');
                if (semi != std::string::npos) name.resize(semi);
                name = to_upper_ascii(name);
                std::string full = job.prefix.empty() ? name : (job.prefix + "/" + name);
                if (flags & 0x02u) {
                    stack.push_back({elba, elen, std::move(full)});
                } else {
                    out[full] = {elba, elen};
                }
            }
            pos += rlen;
        }
    }
    return !out.empty();
}

static uint32_t detect_stm_toc_secs(std::ifstream& fp, uint32_t stm_lba) {
    uint8_t s0[2048];
    if (!read_user_sector(fp, stm_lba, s0)) return 1u;
    const uint32_t first_off = rd_u32_le(s0 + kStCdHdrBytes + 16u);
    if (first_off >= 1u && first_off <= 64u) return first_off;
    return 1u;
}

static void parse_stm_toc_map(std::ifstream& fp, uint32_t stm_lba, uint32_t toc_secs,
                              std::unordered_map<std::string, std::pair<uint32_t, uint32_t>>& out) {
    out.clear();
    std::vector<uint8_t> flat(toc_secs * kStCdPayload);
    uint8_t sec[2048];
    for (uint32_t s = 0; s < toc_secs; ++s) {
        if (!read_user_sector(fp, stm_lba + s, sec)) return;
        std::memcpy(flat.data() + s * kStCdPayload, sec + kStCdHdrBytes, kStCdPayload);
    }
    for (size_t pos = 0; pos + 20u <= flat.size(); pos += 20u) {
        if (flat[pos] == 0) break;
        char fn_buf[13] = {};
        std::memcpy(fn_buf, flat.data() + pos, 12u);
        std::string fn = to_upper_ascii(std::string(fn_buf));
        const uint32_t sz = rd_u32_le(flat.data() + pos + 12u);
        const uint32_t off = rd_u32_le(flat.data() + pos + 16u);
        out[fn] = {sz, off};
    }
}

static void scan_dir_for_jp_discs_locked(const fs::path& dir) {
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return;
    if (dir == g_last_hint_dir && !g_jp_bin_d1.empty() && !g_jp_bin_d2.empty()) return;
    g_last_hint_dir = dir;

    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = to_upper_ascii(entry.path().extension().string());
        if (ext != ".CUE" && ext != ".BIN") continue;
        fs::path bin_p = resolve_bin_from_cue_or_bin(entry.path());
        if (bin_p.empty()) continue;
        if (bin_p == g_jp_bin_d1 || bin_p == g_jp_bin_d2) continue;

        /* Quick ISO9660 root check for SLPS_017.80 (JP Disc 1) / SLPS_017.81 (JP Disc 2) */
        std::ifstream fp(bin_p, std::ios::binary);
        if (!fp) continue;
        uint8_t pvd[2048];
        if (!read_user_sector(fp, 16u, pvd) || std::memcmp(pvd + 1, "CD001", 5) != 0) continue;
        const uint32_t root_lba = rd_u32_le(pvd + 156 + 2);
        uint8_t root_sec[2048];
        if (!read_user_sector(fp, root_lba, root_sec)) continue;
        const std::string root_str(reinterpret_cast<const char*>(root_sec), sizeof(root_sec));
        if (root_str.find("SLPS_017.80") != std::string::npos) {
            g_jp_bin_d1 = bin_p;
        } else if (root_str.find("SLPS_017.81") != std::string::npos) {
            g_jp_bin_d2 = bin_p;
        }
    }
}

static void load_config_locked() {
    if (g_config_loaded) return;
    g_config_loaded = true;
    std::error_code ec;
    fs::path p = voice_config_path();
    if (!fs::is_regular_file(p, ec)) return;
    std::ifstream in(p);
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.front())) || s.front() == '"')) s.erase(s.begin());
            while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.back())) || s.back() == '"')) s.pop_back();
        };
        trim(k);
        trim(v);
        if (k == "voice_language") {
            g_voice_ja.store(v == "ja" || v == "jp" || v == "1", std::memory_order_relaxed);
        }
    }
}

static void save_config_locked() {
    std::ofstream out(voice_config_path(), std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "# Thousand Arms PC — Voice Language Configuration\n";
    out << "voice_language = \"" << (g_voice_ja.load(std::memory_order_relaxed) ? "ja" : "en") << "\"\n";
}

static void activate_stm_locked(StmArchive& stm) {
    if (stm.active) return;

    std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> jp_toc;
    parse_stm_toc_map(g_jp_fp, stm.jp_lba, stm.jp_toc_secs, jp_toc);

    /* Read US raw TOC sectors */
    stm.patched_toc_raw.resize(stm.us_toc_secs);
    std::vector<uint8_t> flat(stm.us_toc_secs * kStCdPayload);
    for (uint32_t s = 0; s < stm.us_toc_secs; ++s) {
        if (!read_raw_sector(g_us_fp, stm.us_lba + s, stm.patched_toc_raw[s].data())) {
            stm.patched_toc_raw.clear();
            return;
        }
        std::memcpy(flat.data() + s * kStCdPayload,
                    stm.patched_toc_raw[s].data() + kMode2UserOff + kStCdHdrBytes,
                    kStCdPayload);
    }

    /* Count total JP .VAG sectors needed for this .STM (+1 sector per US-only .VAG to silence it) */
    uint32_t needed_secs = 0;
    for (size_t pos = 0; pos + 20u <= flat.size(); pos += 20u) {
        if (flat[pos] == 0) break;
        char fn_buf[13] = {};
        std::memcpy(fn_buf, flat.data() + pos, 12u);
        std::string fn = to_upper_ascii(std::string(fn_buf));
        if (!ends_with_ci(fn, ".VAG")) continue;
        auto it = jp_toc.find(fn);
        if (it == jp_toc.end()) {
            needed_secs += 1u;
        } else {
            needed_secs += (it->second.first + kStCdPayload - 1u) / kStCdPayload;
        }
    }

    uint32_t base_lba = 0;
    if (stm.pinned_main) {
        base_lba = kVirtMainBase;
    } else if (stm.pinned_bt) {
        base_lba = kVirtBtBase;
    } else {
        if (g_roll_cursor + needed_secs > kVirtRollEnd) {
            g_roll_cursor = kVirtRollBase;
        }
        base_lba = g_roll_cursor;
        g_roll_cursor += needed_secs;
        /* Evict any previously active rolling STM overlapping [base_lba, base_lba + needed_secs) */
        for (auto& other : g_stms) {
            if (&other == &stm || !other.active || other.pinned_main || other.pinned_bt) continue;
            if (other.alloc_start < base_lba + needed_secs && other.alloc_end > base_lba) {
                other.active = false;
                other.patched_toc_raw.clear();
                other.extents.clear();
            }
        }
    }

    /* Patch .VAG entries in flat TOC and build sorted extents */
    stm.extents.clear();
    uint32_t cur_v = base_lba;
    for (size_t pos = 0; pos + 20u <= flat.size(); pos += 20u) {
        if (flat[pos] == 0) break;
        char fn_buf[13] = {};
        std::memcpy(fn_buf, flat.data() + pos, 12u);
        std::string fn = to_upper_ascii(std::string(fn_buf));
        if (!ends_with_ci(fn, ".VAG")) continue;
        auto it = jp_toc.find(fn);
        if (it == jp_toc.end()) {
            /* US-only .VAG (e.g. extra split dialogue line like TK0610-3.VAG or US-added BTV*.VAG):
             * redirect to a 1-sector silent VAG so English audio never leaks in Japanese mode. */
            const uint32_t us_off = rd_u32_le(flat.data() + pos + 16u);
            wr_u32_le(flat.data() + pos + 12u, 96u);
            wr_u32_le(flat.data() + pos + 16u, cur_v - stm.us_lba);
            stm.extents.push_back({cur_v, cur_v + 1u, stm.us_lba + us_off, true});
            cur_v += 1u;
            continue;
        }
        const uint32_t jp_sz = it->second.first;
        const uint32_t jp_off = it->second.second;
        const uint32_t jp_nsec = (jp_sz + kStCdPayload - 1u) / kStCdPayload;
        if (jp_nsec == 0) continue;

        wr_u32_le(flat.data() + pos + 12u, jp_sz);
        wr_u32_le(flat.data() + pos + 16u, cur_v - stm.us_lba);
        stm.extents.push_back({cur_v, cur_v + jp_nsec, stm.jp_lba + jp_off, false});
        cur_v += jp_nsec;
    }

    /* Write patched TOC payload back into raw 2352-byte sectors */
    for (uint32_t s = 0; s < stm.us_toc_secs; ++s) {
        std::memcpy(stm.patched_toc_raw[s].data() + kMode2UserOff + kStCdHdrBytes,
                    flat.data() + s * kStCdPayload,
                    kStCdPayload);
    }

    stm.alloc_start = base_lba;
    stm.alloc_end = cur_v;
    stm.active = true;
}

static void on_disc_mounted(const char* iso_path) {
    if (!iso_path || !iso_path[0]) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();

    g_active_disc = 0;
    g_us_fp.close();
    g_jp_fp.close();
    g_str_maps.clear();
    g_stms.clear();
    g_roll_cursor = kVirtRollBase;

    const fs::path us_in = fs::u8path(iso_path);
    scan_dir_for_jp_discs_locked(us_in.parent_path());

    const fs::path us_bin = resolve_bin_from_cue_or_bin(us_in);
    if (us_bin.empty()) return;

    g_us_fp.open(us_bin, std::ios::binary);
    if (!g_us_fp) return;

    std::unordered_map<std::string, IsoEntry> us_files;
    if (!parse_iso9660_files(g_us_fp, us_files)) {
        g_us_fp.close();
        return;
    }

    if (us_files.count("SLUS_008.45")) g_active_disc = 1;
    else if (us_files.count("SLUS_008.58")) g_active_disc = 2;
    else {
        g_us_fp.close();
        return;
    }

    const fs::path jp_bin = (g_active_disc == 1) ? g_jp_bin_d1 : g_jp_bin_d2;
    if (jp_bin.empty()) {
        g_us_fp.close();
        return;
    }

    g_jp_fp.open(jp_bin, std::ios::binary);
    if (!g_jp_fp) {
        g_us_fp.close();
        return;
    }

    std::unordered_map<std::string, IsoEntry> jp_files;
    if (!parse_iso9660_files(g_jp_fp, jp_files)) {
        g_us_fp.close();
        g_jp_fp.close();
        return;
    }

    for (const auto& kv : us_files) {
        const std::string& path = kv.first;
        auto jit = jp_files.find(path);
        if (jit == jp_files.end()) continue;

        if (ends_with_ci(path, ".STR") && path.find("MOVIE/S") == 0) {
            StrMap sm;
            sm.us_lba = kv.second.lba;
            sm.us_secs = (kv.second.size + 2047u) / 2048u;
            sm.jp_lba = jit->second.lba;
            sm.jp_secs = (jit->second.size + 2047u) / 2048u;
            sm.name = path;
            g_str_maps.push_back(sm);
        } else if (ends_with_ci(path, ".STM")) {
            StmArchive sa;
            sa.name = path;
            sa.us_lba = kv.second.lba;
            sa.us_toc_secs = detect_stm_toc_secs(g_us_fp, sa.us_lba);
            sa.jp_lba = jit->second.lba;
            sa.jp_toc_secs = detect_stm_toc_secs(g_jp_fp, sa.jp_lba);
            sa.pinned_main = (path == "DATA/MAIN.STM");
            sa.pinned_bt = (path == "DATA/BT.STM");
            g_stms.push_back(std::move(sa));
        }
    }

    std::fprintf(stderr, "[tapc_undub] Disc %d paired with JP disc: %zu .STM archives + %zu .STR movies ready (voice=%s)\n",
                 g_active_disc, g_stms.size(), g_str_maps.size(),
                 g_voice_ja.load(std::memory_order_relaxed) ? "ja" : "en");
}

static int cdrom_sector_override(uint32_t lba, uint8_t* raw_2352_out) {
    if (!g_voice_ja.load(std::memory_order_relaxed)) return 0;

    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_jp_fp.is_open()) return 0;

    /* 1. Virtual JP .VAG sectors (lba >= 340000) */
    if (lba >= kVirtMainBase) {
        for (const auto& stm : g_stms) {
            if (!stm.active || lba < stm.alloc_start || lba >= stm.alloc_end) continue;
            auto it = std::upper_bound(
                stm.extents.begin(), stm.extents.end(), lba,
                [](uint32_t val, const VagExtent& e) { return val < e.virt_end; });
            if (it != stm.extents.end() && lba >= it->virt_start && lba < it->virt_end) {
                if (it->silent) {
                    if (read_raw_sector(g_us_fp, it->jp_lba, raw_2352_out)) {
                        uint8_t* payload = raw_2352_out + kMode2UserOff + kStCdHdrBytes;
                        std::memset(payload, 0, kStCdPayload);
                        /* Valid 96-byte silent PS1 VAGp (22050 Hz, 3 silent ADPCM blocks with 0x07 end flag) */
                        payload[0] = 'V'; payload[1] = 'A'; payload[2] = 'G'; payload[3] = 'p';
                        payload[7] = 0x03u;       /* version 3 */
                        payload[15] = 0x30u;      /* data size = 48 bytes (3 blocks) */
                        payload[18] = 0x56u; payload[19] = 0x22u; /* 22050 Hz */
                        payload[48 + 32 + 1] = 0x07u; /* ADPCM end flag on block 2 */
                        patch_raw_msf(raw_2352_out, lba);
                        return 1;
                    }
                } else {
                    const uint32_t jp_lba = it->jp_lba + (lba - it->virt_start);
                    if (read_raw_sector(g_jp_fp, jp_lba, raw_2352_out)) {
                        patch_raw_msf(raw_2352_out, lba);
                        return 1;
                    }
                }
            }
        }
        return 0;
    }

    /* 2. MOVIE/S00..S10.STR anime cutscenes */
    for (const auto& sm : g_str_maps) {
        if (lba >= sm.us_lba && lba < sm.us_lba + sm.us_secs) {
            const uint32_t off = lba - sm.us_lba;
            if (off == 0u && !sm.name.empty()) {
                tapc_hd_fmv_try_play(sm.name.c_str(), g_voice_ja.load(std::memory_order_relaxed) ? 1 : 0);
            }
            if (off < sm.jp_secs) {
                if (read_raw_sector(g_jp_fp, sm.jp_lba + off, raw_2352_out)) {
                    patch_raw_msf(raw_2352_out, lba);
                    return 1;
                }
            }
            return 0;
        }
    }

    /* 3. .STM TOC sectors -> lazily patch .VAG entries to virtual JP LBAs */
    for (auto& stm : g_stms) {
        if (lba >= stm.us_lba && lba < stm.us_lba + stm.us_toc_secs) {
            activate_stm_locked(stm);
            const uint32_t idx = lba - stm.us_lba;
            if (stm.active && idx < stm.patched_toc_raw.size()) {
                std::memcpy(raw_2352_out, stm.patched_toc_raw[idx].data(), kSectorRaw);
                return 1;
            }
            return 0;
        }
    }

    return 0;
}

} // namespace

extern "C" {

void tapc_undub_init(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();
    if (g_initialized) return;
    g_initialized = true;
    cdrom_set_sector_override(cdrom_sector_override);
    cdrom_set_disc_mount_cb(on_disc_mounted);
}

int tapc_voice_get_japanese(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();
    return g_voice_ja.load(std::memory_order_relaxed) ? 1 : 0;
}

void tapc_voice_set_japanese(int is_ja) {
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();
    g_voice_ja.store(is_ja != 0, std::memory_order_relaxed);
    save_config_locked();
}

void tapc_voice_hint_us_disc_path(const char* path) {
    if (!path || !path[0]) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();
    scan_dir_for_jp_discs_locked(fs::u8path(path).parent_path());
}

int tapc_voice_jp_discs_available(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    load_config_locked();
    int mask = 0;
    if (!g_jp_bin_d1.empty()) mask |= 1;
    if (!g_jp_bin_d2.empty()) mask |= 2;
    return mask;
}

} // extern "C"
