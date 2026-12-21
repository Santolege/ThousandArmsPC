/*
 * Thousand Arms PC — Native Port Enhancements, VWF Dialogue Engine & Localization Plugin
 * ======================================================================================
 * Linked via EXTRAS_SOURCES into `Thousand Arms PC.exe`.
 *
 * Implements:
 *  1. Crisp proportional Variable-Width Font (VWF) + Dynamic Auto-Condense
 *     for Cyrillic (Russian + Ukrainian: А-Я, а-я, Ё, ё, І, і, Ї, ї, Є, є, Ґ, ґ,
 *     «, », —, №, …) + ASCII + PS1 button icons ({TRI},{CIR},{CRS},{SQR} -> 0xB1..0xB4).
 *  2. Exact pre-measurement hook at `0x8002030C` (`FT_StrLenVisible`), line-parser
 *     hook at `0x800203D8` (`FT_ParseLine`), multi-line word-wrap at `0x800205D8`
 *     (`FT_SetStringTexture`), VWF/dynamic rasterizer at `0x80020B50`
 *     (`FT_RasterizeToVRAM`), `#S0..#S9` slot translator at `0x80021320`, and
 *     `POLY_FT4` dialogue-box fit clamp at `0x8002110C` — guaranteeing zero
 *     clipped or disappearing words in any dialogue box or menu.
 *  3. Live `.TEX` graphical UI sprite localization (`0x8001CE68`, `0x8001D13C`,
 *     `0x8001D5A8`) for `FileNo.1..3` -> `Файл №1..3`, `SLOT 1..2` -> `СЛОТ 1..2`,
 *     Camp/Status/Config buttons, Title Screen `START`/`CONTINUE`, `Now Loading`,
 *     `PAUSE`, `GAME OVER`, `PRINT CLUB`, and all 14 Save Chapter Titles.
 *  4. Native "EXIT GAME" / "ВЫХОД ИЗ ИГРЫ" / "ВИХІД З ГРИ" 3rd row on the Title Screen.
 */

#include "cpu_state.h"
#include "func_override.h"
#include "gpu.h"
#include "mod_plugins.h"
#include "pgxp.h"
#include "psx_cycles.h"
#include "text_xlate.h"
#include "tapc_trophies_cheats.h"
#include "tapc_hd_title.h"
#include "tapc_qol.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <unordered_map>
#include <vector>

extern "C" void psx_tapc_set_export_text_handler(int (*fn)(void));

extern "C" {
#ifdef _WIN32
// Request high-performance discrete GPU (NVIDIA Optimus / AMD Switchable Graphics)
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif
static std::atomic<int> g_tapc_mc_checking_frames{0};
int tapc_mc_checking_turbo_active(void) {
    int rem = g_tapc_mc_checking_frames.load(std::memory_order_relaxed);
    if (rem <= 0) return 0;
    g_tapc_mc_checking_frames.fetch_sub(1, std::memory_order_relaxed);
    return 1;
}
}

namespace {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// FNV-1a 64-bit hash (matches tools/export_thousand_arms_text.py)
// ---------------------------------------------------------------------------
inline uint64_t fnv1a_64(const uint8_t* data, size_t len) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

inline uint64_t fnv1a_64_str(const std::string& s) {
    return fnv1a_64(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// ---------------------------------------------------------------------------
// Single-byte glyph codes (0x88..0xFF) for Cyrillic + Ukrainian
// Note: 0x00..0x7F (ASCII) and 0xB1..0xB4 (PS1 controller button icons) are
// preserved natively!
// ---------------------------------------------------------------------------
enum CustomGlyphCode : uint8_t {
    GLYPH_UKR_I_CAP  = 0x88, // І
    GLYPH_UKR_I_SML  = 0x89, // і
    GLYPH_UKR_G_SML  = 0x8A, // ґ
    GLYPH_UKR_G_CAP  = 0x8B, // Ґ
    GLYPH_UKR_YE_CAP = 0x8C, // Є
    GLYPH_UKR_YE_SML = 0x8D, // є
    GLYPH_UKR_YI_CAP = 0x8E, // Ї
    GLYPH_UKR_YI_SML = 0x8F, // ї
    GLYPH_RU_YO_CAP  = 0x90, // Ё
    GLYPH_RU_YO_SML  = 0x91, // ё
    GLYPH_LQUOTE     = 0x92, // «
    GLYPH_RQUOTE     = 0x93, // »
    GLYPH_EMDASH     = 0x94, // —
    GLYPH_NUMERO     = 0x95, // №
    GLYPH_ELLIPSIS   = 0x96, // …
    // 0xC0..0xDF: А..Я (32 uppercase)
    // 0xE0..0xFF: а..я (32 lowercase)
};

struct GlyphDef {
    uint8_t code;
    const char* rows[12]; // Up to 5 cols ('#' = ink, '.' = transparent)
};

// Compact, razor-sharp 12px Cyrillic glyphs (4px standard lowercase for clean
// VWF density, 5px for wide letters Ж/М/Ф/Ш/Щ/Ы/Ю & uppercase, 3px for І/і/Ї/ї)
static const GlyphDef kCyrillicGlyphs[] = {
    // --- Special Ukrainian, Yo & Punctuation ---
    {GLYPH_UKR_I_CAP,  {".....","###..",".#...",".#...",".#...",".#...",".#...",".#...",".#...","###..",".....","....."}},
    {GLYPH_UKR_I_SML,  {".....",".....",".#...",".....","##...",".#...",".#...",".#...",".#...","###..",".....","....."}},
    {GLYPH_UKR_G_CAP,  {"...#.","####.","#....","#....","#....","#....","#....","#....","#....","#....",".....","....."}},
    {GLYPH_UKR_G_SML,  {".....",".....","...#.","####.","#....","#....","#....","#....","#....","#....",".....","....."}},
    {GLYPH_UKR_YE_CAP, {".....",".##..","#..#.","#....","#....","###..","#....","#....","#..#.",".##..",".....","....."}},
    {GLYPH_UKR_YE_SML, {".....",".....",".....",".....",".##..","#..#.","###..","#....","#..#.",".##..",".....","....."}},
    {GLYPH_UKR_YI_CAP, {"#.#..",".....","###..",".#...",".#...",".#...",".#...",".#...",".#...","###..",".....","....."}},
    {GLYPH_UKR_YI_SML, {".....","#.#..",".....","##...",".#...",".#...",".#...",".#...",".#...","###..",".....","....."}},
    {GLYPH_RU_YO_CAP,  {"#.#..","####.","#....","#....","###..","#....","#....","#....","#....","####.",".....","....."}},
    {GLYPH_RU_YO_SML,  {".....",".....","#.#..",".....",".##..","#..#.","####.","#....","#..#.",".##..",".....","....."}},
    {GLYPH_LQUOTE,     {".....",".....",".....","..#.#",".#.#.","#.#..",".#.#.","..#.#",".....",".....",".....","....."}},
    {GLYPH_RQUOTE,     {".....",".....",".....","#.#..",".#.#.","..#.#",".#.#.","#.#..",".....",".....",".....","....."}},
    {GLYPH_EMDASH,     {".....",".....",".....",".....",".....","####.",".....",".....",".....",".....",".....","....."}},
    {GLYPH_NUMERO,     {".....","#.#.#","##.##","#.#.#","#.###","#.#..","#.#.#",".....",".....",".....",".....","....."}},
    {GLYPH_ELLIPSIS,   {".....",".....",".....",".....",".....",".....",".....",".....",".....","#.#.#",".....","....."}},

    // --- Uppercase Russian А..Я (0xC0..0xDF) ---
    {0xC0, {".....",".##..","#..#.","#..#.","#..#.","####.","#..#.","#..#.","#..#.","#..#.",".....","....."}}, // А
    {0xC1, {".....","####.","#....","#....","###..","#..#.","#..#.","#..#.","#..#.","###..",".....","....."}}, // Б
    {0xC2, {".....","###..","#..#.","#..#.","###..","#..#.","#..#.","#..#.","#..#.","###..",".....","....."}}, // В
    {0xC3, {".....","####.","#....","#....","#....","#....","#....","#....","#....","#....",".....","....."}}, // Г
    {0xC4, {".....",".##..",".#.#.",".#.#.",".#.#.",".#.#.",".#.#.",".#.#.","#####","#...#","#...#","....."}}, // Д
    {0xC5, {".....","####.","#....","#....","#....","###..","#....","#....","#....","####.",".....","....."}}, // Е
    {0xC6, {".....","#.#.#","#.#.#","#.#.#",".###.",".###.","#.#.#","#.#.#","#.#.#","#.#.#",".....","....."}}, // Ж
    {0xC7, {".....",".##..","#..#.","...#.","...#.",".##..","...#.","...#.","#..#.",".##..",".....","....."}}, // З
    {0xC8, {".....","#..#.","#..#.","#.##.","#.##.","##.#.","##.#.","#..#.","#..#.","#..#.",".....","....."}}, // И
    {0xC9, {".##..","#..#.","#..#.","#.##.","##.#.","#..#.","#..#.","#..#.","#..#.","#..#.",".....","....."}}, // Й
    {0xCA, {".....","#..#.","#.#..","##...","##...","#.#..","#.#..","#..#.","#..#.","#..#.",".....","....."}}, // К
    {0xCB, {".....",".###.",".#.#.",".#.#.",".#.#.",".#.#.",".#.#.","#..#.","#..#.","#..#.",".....","....."}}, // Л
    {0xCC, {".....","#...#","##.##","#.#.#","#.#.#","#...#","#...#","#...#","#...#","#...#",".....","....."}}, // М
    {0xCD, {".....","#..#.","#..#.","#..#.","#..#.","####.","#..#.","#..#.","#..#.","#..#.",".....","....."}}, // Н
    {0xCE, {".....",".##..","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.",".##..",".....","....."}}, // О
    {0xCF, {".....","####.","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.",".....","....."}}, // П
    {0xD0, {".....","###..","#..#.","#..#.","#..#.","###..","#....","#....","#....","#....",".....","....."}}, // Р
    {0xD1, {".....",".##..","#..#.","#....","#....","#....","#....","#....","#..#.",".##..",".....","....."}}, // С
    {0xD2, {".....","#####","..#..","..#..","..#..","..#..","..#..","..#..","..#..","..#..",".....","....."}}, // Т
    {0xD3, {".....","#..#.","#..#.","#..#.","#..#.",".###.","...#.","...#.","#..#.",".##..",".....","....."}}, // У
    {0xD4, {".....","..#..",".###.","#.#.#","#.#.#","#.#.#",".###.","..#..","..#..","..#..",".....","....."}}, // Ф
    {0xD5, {".....","#..#.","#..#.",".##..",".##..",".##..",".##..","#..#.","#..#.","#..#.",".....","....."}}, // Х
    {0xD6, {".....","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.","#..#.","#####","....#","....#","....."}}, // Ц
    {0xD7, {".....","#..#.","#..#.","#..#.","#..#.",".###.","...#.","...#.","...#.","...#.",".....","....."}}, // Ч
    {0xD8, {".....","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#####",".....","....."}}, // Ш
    {0xD9, {".....","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#####","....#","....#","....."}}, // Щ
    {0xDA, {".....","##...",".#...",".#...",".##..",".#.#.",".#.#.",".#.#.",".#.#.",".##..",".....","....."}}, // Ъ
    {0xDB, {".....","#...#","#...#","#...#","###.#","#.#.#","#.#.#","#.#.#","#.#.#","###.#",".....","....."}}, // Ы
    {0xDC, {".....","#....","#....","#....","###..","#..#.","#..#.","#..#.","#..#.","###..",".....","....."}}, // Ь
    {0xDD, {".....",".##..","#..#.","...#.","...#.",".###.","...#.","...#.","#..#.",".##..",".....","....."}}, // Э
    {0xDE, {".....","#.##.","#.#.#","#.#.#","###.#","#.#.#","#.#.#","#.#.#","#.#.#","#.##.",".....","....."}}, // Ю
    {0xDF, {".....",".###.","#..#.","#..#.","#..#.",".###.",".#.#.","#..#.","#..#.","#..#.",".....","....."}}, // Я

    // --- Lowercase Russian а..я (0xE0..0xFF) — crisp 4px standard / 5px wide ---
    {0xE0, {".....",".....",".....",".....",".###.","...#.",".###.","#..#.","#..#.",".###.",".....","....."}}, // а
    {0xE1, {".....",".##..","#....","#....","###..","#..#.","#..#.","#..#.","#..#.","###..",".....","....."}}, // б
    {0xE2, {".....",".....",".....",".....","###..","#..#.","###..","#..#.","#..#.","###..",".....","....."}}, // в
    {0xE3, {".....",".....",".....",".....","####.","#....","#....","#....","#....","#....",".....","....."}}, // г
    {0xE4, {".....",".....",".....",".....",".##..",".#.#.",".#.#.",".#.#.","####.","#..#.","#..#.","....."}}, // д
    {0xE5, {".....",".....",".....",".....",".##..","#..#.","####.","#....","#..#.",".##..",".....","....."}}, // е
    {0xE6, {".....",".....",".....",".....","#.#.#","#.#.#",".###.",".###.","#.#.#","#.#.#",".....","....."}}, // ж
    {0xE7, {".....",".....",".....",".....","###..","...#.",".##..","...#.","...#.","###..",".....","....."}}, // з
    {0xE8, {".....",".....",".....",".....","#..#.","#.##.","##.#.","#..#.","#..#.","#..#.",".....","....."}}, // и
    {0xE9, {".....",".....",".##..",".....","#..#.","#.##.","##.#.","#..#.","#..#.","#..#.",".....","....."}}, // й
    {0xEA, {".....",".....",".....",".....","#..#.","#.#..","##...","##...","#.#..","#..#.",".....","....."}}, // к
    {0xEB, {".....",".....",".....",".....",".###.",".#.#.",".#.#.",".#.#.","#..#.","#..#.",".....","....."}}, // л
    {0xEC, {".....",".....",".....",".....","#...#","##.##","#.#.#","#...#","#...#","#...#",".....","....."}}, // м
    {0xED, {".....",".....",".....",".....","#..#.","#..#.","####.","#..#.","#..#.","#..#.",".....","....."}}, // н
    {0xEE, {".....",".....",".....",".....",".##..","#..#.","#..#.","#..#.","#..#.",".##..",".....","....."}}, // о
    {0xEF, {".....",".....",".....",".....","####.","#..#.","#..#.","#..#.","#..#.","#..#.",".....","....."}}, // п
    {0xF0, {".....",".....",".....",".....","###..","#..#.","#..#.","#..#.","###..","#....","#....","....."}}, // р
    {0xF1, {".....",".....",".....",".....",".###.","#....","#....","#....","#....",".###.",".....","....."}}, // с
    {0xF2, {".....",".....",".....",".....","#####","..#..","..#..","..#..","..#..","..#..",".....","....."}}, // т
    {0xF3, {".....",".....",".....",".....","#..#.","#..#.","#..#.",".###.","...#.","#..#.",".##..","....."}}, // у
    {0xF4, {".....",".....",".....","..#..",".###.","#.#.#","#.#.#","#.#.#",".###.","..#..","..#..","....."}}, // ф
    {0xF5, {".....",".....",".....",".....","#..#.",".##..",".##..",".##..","#..#.","#..#.",".....","....."}}, // х
    {0xF6, {".....",".....",".....",".....","#..#.","#..#.","#..#.","#..#.","####.","...#.","...#.","....."}}, // ц
    {0xF7, {".....",".....",".....",".....","#..#.","#..#.",".###.","...#.","...#.","...#.",".....","....."}}, // ч
    {0xF8, {".....",".....",".....",".....","#.#.#","#.#.#","#.#.#","#.#.#","#.#.#","#####",".....","....."}}, // ш
    {0xF9, {".....",".....",".....",".....","#.#.#","#.#.#","#.#.#","#.#.#","#####","....#","....#","....."}}, // щ
    {0xFA, {".....",".....",".....",".....","##...",".#...",".##..",".#.#.",".#.#.",".##..",".....","....."}}, // ъ
    {0xFB, {".....",".....",".....",".....","#...#","#...#","###.#","#.#.#","#.#.#","###.#",".....","....."}}, // ы
    {0xFC, {".....",".....",".....",".....","#....","#....","###..","#..#.","#..#.","###..",".....","....."}}, // ь
    {0xFD, {".....",".....",".....",".....","###..","...#.",".##..","...#.","...#.","###..",".....","....."}}, // э
    {0xFE, {".....",".....",".....",".....","#.##.","#.#.#","###.#","#.#.#","#.#.#","#.##.",".....","....."}}, // ю
    {0xFF, {".....",".....",".....",".....",".###.","#..#.",".###.",".#.#.","#..#.","#..#.",".....","....."}}, // я
};

static uint8_t encode_unicode_to_glyph(uint32_t cp) {
    if (cp < 0x80) return static_cast<uint8_t>(cp);
    if (cp >= 0xB1 && cp <= 0xB4) return static_cast<uint8_t>(cp);
    if (cp >= 0x0410 && cp <= 0x042F) return static_cast<uint8_t>(0xC0 + (cp - 0x0410));
    if (cp >= 0x0430 && cp <= 0x044F) return static_cast<uint8_t>(0xE0 + (cp - 0x0430));
    switch (cp) {
        case 0x0401: return GLYPH_RU_YO_CAP;
        case 0x0451: return GLYPH_RU_YO_SML;
        case 0x0406: return GLYPH_UKR_I_CAP;
        case 0x0456: return GLYPH_UKR_I_SML;
        case 0x0407: return GLYPH_UKR_YI_CAP;
        case 0x0457: return GLYPH_UKR_YI_SML;
        case 0x0404: return GLYPH_UKR_YE_CAP;
        case 0x0454: return GLYPH_UKR_YE_SML;
        case 0x0490: return GLYPH_UKR_G_CAP;
        case 0x0491: return GLYPH_UKR_G_SML;
        case 0x00AB: return GLYPH_LQUOTE;
        case 0x00BB: return GLYPH_RQUOTE;
        case 0x2014:
        case 0x2013: return GLYPH_EMDASH;
        case 0x2116: return GLYPH_NUMERO;
        case 0x2026: return GLYPH_ELLIPSIS;
        case 0x2019:
        case 0x2018:
        case 0x02BC: return '\'';
        case 0x201C:
        case 0x201D: return '"';
        case 0x00A0: return ' ';
        default:     return '?';
    }
}

// Convert `{TRI}`, `{CIR}`, `{CRS}`, `{SQR}` tokens to raw PS1 button bytes 0xB1..0xB4,
// and `{TAB:<px>}` pixel-column markers to `@` + `(0x80 | (px/2))`.
static std::string decode_button_tokens_raw(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '{') {
            if (i + 4 < s.size() && s[i + 4] == '}') {
                if (std::memcmp(s.data() + i, "{TRI}", 5) == 0) { out.push_back(static_cast<char>(0xB1)); i += 5; continue; }
                if (std::memcmp(s.data() + i, "{CIR}", 5) == 0) { out.push_back(static_cast<char>(0xB2)); i += 5; continue; }
                if (std::memcmp(s.data() + i, "{CRS}", 5) == 0) { out.push_back(static_cast<char>(0xB3)); i += 5; continue; }
                if (std::memcmp(s.data() + i, "{SQR}", 5) == 0) { out.push_back(static_cast<char>(0xB4)); i += 5; continue; }
            }
            if (i + 6 < s.size() && std::memcmp(s.data() + i, "{TAB:", 5) == 0) {
                size_t j = i + 5;
                int px = 0;
                while (j < s.size() && s[j] >= '0' && s[j] <= '9') {
                    px = px * 10 + (s[j] - '0');
                    ++j;
                }
                if (j < s.size() && s[j] == '}') {
                    const uint8_t half_px = static_cast<uint8_t>(std::clamp((px + 1) / 2, 0, 127));
                    out.push_back('@');
                    out.push_back(static_cast<char>(0x80u | half_px));
                    i = j + 1;
                    continue;
                }
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}

static std::string utf8_to_game_bytes(const std::string& utf8_with_tokens) {
    const std::string utf8 = decode_button_tokens_raw(utf8_with_tokens);
    std::string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        if (c == '@' && i + 1 < utf8.size() && (static_cast<uint8_t>(utf8[i + 1]) & 0x80u) != 0u) {
            out.push_back('@');
            out.push_back(utf8[i + 1]);
            i += 2;
            continue;
        }
        if (c >= 0xB1 && c <= 0xB4) {
            out.push_back(static_cast<char>(c));
            i += 1;
            continue;
        }
        uint32_t cp = 0;
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = ((c & 0x0F) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            i += 4;
            cp = '?';
        } else {
            i += 1;
            cp = '?';
        }
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else {
            const uint8_t mapped = encode_unicode_to_glyph(cp);
            if (mapped >= 0x80u) {
                out.push_back(static_cast<char>(mapped));
            } else if (cp >= 0x00A0u && cp <= 0xFFFFu) {
                /* 4-byte non-zero BMP Unicode escape for FR/DE/IT/ES/PL/CJK/KO */
                out.push_back(static_cast<char>(0x1Bu));
                out.push_back(static_cast<char>(0x80u | ((cp >> 10) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 4) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x0Fu)));
            } else {
                out.push_back(static_cast<char>(mapped));
            }
        }
    }
    return out;
}

static constexpr int kTapcLangCount = 11;
static const char* const kTapcLangCodes[kTapcLangCount] = {
    "en", "ru", "uk", "fr", "de", "it", "es", "pl", "zh_tw", "zh_cn", "ko"
};

static int tapc_lang_code_to_id(const char* lang) {
    if (!lang || !lang[0]) return 0;
    for (int i = 0; i < kTapcLangCount; ++i) {
        if (std::strcmp(lang, kTapcLangCodes[i]) == 0) return i;
    }
    if (std::strcmp(lang, "zh-TW") == 0 || std::strcmp(lang, "zh_Hant") == 0) return 8;
    if (std::strcmp(lang, "zh-CN") == 0 || std::strcmp(lang, "zh_Hans") == 0) return 9;
    return 0;
}

static inline bool tapc_is_localized_lang(const char* lang) {
    return tapc_lang_code_to_id(lang) > 0;
}

static inline bool decode_esc_unicode(const uint8_t* bytes, size_t len, size_t i, uint32_t& out_cp) {
    if (i + 3 >= len || bytes[i] != 0x1Bu) return false;
    const uint8_t b1 = bytes[i + 1], b2 = bytes[i + 2], b3 = bytes[i + 3];
    if ((b1 & 0x80u) == 0 || (b2 & 0x80u) == 0 || (b3 & 0x80u) == 0) return false;
    out_cp = ((static_cast<uint32_t>(b1 & 0x3Fu)) << 10) |
             ((static_cast<uint32_t>(b2 & 0x3Fu)) << 4) |
             static_cast<uint32_t>(b3 & 0x0Fu);
    return true;
}

// ---------------------------------------------------------------------------
// Host-Side VWF Bitmap Cache & Guest Arenas (Expansion 1: 0x9F000000+)
// ---------------------------------------------------------------------------
struct HostGlyphCell {
    uint8_t defined = 0;
    uint8_t px[12][12] = {}; // 4bpp values (0..3), up to 12x12 for CJK/Hangul & Latin
    uint8_t x_min = 0;
    uint8_t ink_w = 4;
    uint8_t advance = 5;     // VWF pixel advance including 1px spacing
};

static std::mutex g_gdi_glyph_mtx;
static std::unordered_map<uint32_t, HostGlyphCell> g_gdi_glyph_cache;

static bool fetch_unicode_glyph_cell(uint32_t cp, HostGlyphCell& out) {
    out = HostGlyphCell{};
    std::lock_guard<std::mutex> lk(g_gdi_glyph_mtx);
    auto it = g_gdi_glyph_cache.find(cp);
    if (it != g_gdi_glyph_cache.end()) {
        out = it->second;
        return true;
    }
#if defined(_WIN32)
    static HDC s_hdc = nullptr;
    static HBITMAP s_hbmp = nullptr;
    static uint32_t* s_bits = nullptr;
    static HFONT s_font_latin = nullptr;
    static HFONT s_font_cjk = nullptr;
    static HFONT s_font_ko = nullptr;
    if (!s_hdc) {
        s_hdc = CreateCompatibleDC(nullptr);
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = 16;
        bmi.bmiHeader.biHeight = -16;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        s_hbmp = CreateDIBSection(s_hdc, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&s_bits), nullptr, 0);
        SelectObject(s_hdc, s_hbmp);
        SetBkMode(s_hdc, TRANSPARENT);
        SetTextColor(s_hdc, RGB(255, 255, 255));
        s_font_latin = CreateFontW(-11, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, NONANTIALIASED_QUALITY, 0, L"Segoe UI");
        s_font_cjk   = CreateFontW(-11, 0, 0, 0, FW_NORMAL,   0, 0, 0, DEFAULT_CHARSET, 0, 0, NONANTIALIASED_QUALITY, 0, L"Microsoft YaHei");
        s_font_ko    = CreateFontW(-11, 0, 0, 0, FW_NORMAL,   0, 0, 0, DEFAULT_CHARSET, 0, 0, NONANTIALIASED_QUALITY, 0, L"Malgun Gothic");
    }
    const bool is_ko  = (cp >= 0xAC00u && cp <= 0xD7AFu) || (cp >= 0x1100u && cp <= 0x11FFu) || (cp >= 0x3130u && cp <= 0x318Fu);
    const bool is_cjk = (cp >= 0x2E80u && cp <= 0x9FFFu) || (cp >= 0xF900u && cp <= 0xFAFFu) || (cp >= 0xFF00u && cp <= 0xFFEFu);
    SelectObject(s_hdc, is_ko ? s_font_ko : (is_cjk ? s_font_cjk : s_font_latin));
    std::memset(s_bits, 0, 16u * 16u * sizeof(uint32_t));
    wchar_t wch = static_cast<wchar_t>(cp & 0xFFFFu);
    TextOutW(s_hdc, 1, 0, &wch, 1);

    int min_x = 12, max_x = -1;
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 12; ++x) {
            const uint32_t v = s_bits[y * 16 + x] & 0xFFu;
            if (v >= 96u) {
                out.px[y][x] = 3u;
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
            }
        }
    }
    if (max_x >= min_x) {
        out.defined = 1;
        out.x_min = static_cast<uint8_t>(min_x);
        out.ink_w = static_cast<uint8_t>(max_x - min_x + 1);
        out.advance = static_cast<uint8_t>(std::min<int>(12, out.ink_w + 1));
    } else {
        out.defined = 1;
        out.x_min = 0;
        out.ink_w = 0;
        out.advance = 4;
    }
#else
    out.defined = 1;
    out.advance = 5;
#endif
    g_gdi_glyph_cache.emplace(cp, out);
    return true;
}

static HostGlyphCell g_cyr_cells[256] = {};
static uint32_t g_cyrillic_sheet_va = 0;
static uint8_t  g_glyph_defined[256] = {};

static constexpr uint32_t kScratchSlots = 128;
static constexpr uint32_t kScratchSlotBytes = 512;
static uint32_t g_scratch_ring_va = 0;
static uint32_t g_scratch_cursor = 0;

static uint32_t g_slot_arena_va = 0; // 10 x 64 bytes for #S0..#S9 translated names
static uint32_t g_orig_slot_va[10] = {};

static void ensure_guest_arenas_initialized() {
    if (g_cyrillic_sheet_va == 0) {
        constexpr uint32_t kSheetBytes = 8u * 12u * 48u;
        g_cyrillic_sheet_va = psx_mod_alloc_guest_memory(kSheetBytes, 64u);
        std::memset(g_glyph_defined, 0, sizeof(g_glyph_defined));
        for (const auto& g : kCyrillicGlyphs) {
            if (g.code < 0x80) continue;
            auto& hc = g_cyr_cells[g.code];
            hc.defined = 1u;
            int min_x = 6, max_x = -1;
            for (int y = 0; y < 12; ++y) {
                const char* line = g.rows[y] ? g.rows[y] : ".....";
                for (int x = 0; x < 5 && line[x]; ++x) {
                    const uint8_t v = (line[x] == '#') ? 1u : 0u;
                    hc.px[y][x] = v;
                    if (v) {
                        if (x < min_x) min_x = x;
                        if (x > max_x) max_x = x;
                    }
                }
            }
            if (max_x >= min_x) {
                hc.x_min = static_cast<uint8_t>(min_x);
                hc.ink_w = static_cast<uint8_t>(max_x - min_x + 1);
                hc.advance = static_cast<uint8_t>(hc.ink_w + 1);
            } else {
                hc.x_min = 0;
                hc.ink_w = 3;
                hc.advance = 4;
            }
            if (g_cyrillic_sheet_va != 0) {
                const uint32_t idx = static_cast<uint32_t>(g.code - 0x80);
                const uint32_t col = idx & 15u;
                const uint32_t row = idx >> 4u;
                const uint32_t cell_base = g_cyrillic_sheet_va + row * (12u * 48u) + col * 3u;
                for (uint32_t y = 0; y < 12u; ++y) {
                    const uint8_t b0 = static_cast<uint8_t>(hc.px[y][0] | (hc.px[y][1] << 4));
                    const uint8_t b1 = static_cast<uint8_t>(hc.px[y][2] | (hc.px[y][3] << 4));
                    const uint8_t b2 = static_cast<uint8_t>(hc.px[y][4] | (hc.px[y][5] << 4));
                    psx_mod_write_byte(cell_base + y * 48u + 0u, b0);
                    psx_mod_write_byte(cell_base + y * 48u + 1u, b1);
                    psx_mod_write_byte(cell_base + y * 48u + 2u, b2);
                }
            }
            g_glyph_defined[g.code] = 1u;
        }
    }
    if (g_scratch_ring_va == 0) {
        g_scratch_ring_va = psx_mod_alloc_guest_memory(kScratchSlots * kScratchSlotBytes, 16u);
    }
    if (g_slot_arena_va == 0) {
        g_slot_arena_va = psx_mod_alloc_guest_memory(10u * 64u, 16u);
    }
}

static uint32_t write_guest_scratch_string(const std::string& encoded) {
    ensure_guest_arenas_initialized();
    if (g_scratch_ring_va == 0) return 0;
    const uint32_t slot = (g_scratch_cursor++) % kScratchSlots;
    const uint32_t dst = g_scratch_ring_va + slot * kScratchSlotBytes;
    const size_t max_len = kScratchSlotBytes - 2u;
    const size_t n = encoded.size() < max_len ? encoded.size() : max_len;
    for (size_t i = 0; i < n; ++i) {
        psx_mod_write_byte(dst + static_cast<uint32_t>(i), static_cast<uint8_t>(encoded[i]));
    }
    psx_mod_write_byte(dst + static_cast<uint32_t>(n), 0u);
    return dst;
}

// Read native ASCII / button icon 6x12 cell from guest FONT.BIN (`*(0x8005BB48) + 64`)
static bool fetch_any_glyph_cell(uint8_t ch, HostGlyphCell& out) {
    ensure_guest_arenas_initialized();
    if (ch == ' ') {
        out = HostGlyphCell{};
        out.defined = 1;
        out.x_min = 0;
        out.ink_w = 0;
        out.advance = 3; // Crisp 3px space in VWF mode
        return true;
    }
    if (ch >= 0x80u && !(ch >= 0xB1u && ch <= 0xB4u)) {
        uint8_t mapped = ch;
        switch (ch) {
            case 0xA8: mapped = GLYPH_RU_YO_CAP;  break;
            case 0xB8: mapped = GLYPH_RU_YO_SML;  break;
            case 0xAA: mapped = GLYPH_UKR_YE_CAP; break;
            case 0xBA: mapped = GLYPH_UKR_YE_SML; break;
            case 0xAF: mapped = GLYPH_UKR_YI_CAP; break;
            case 0xBF: mapped = GLYPH_UKR_YI_SML; break;
            case 0xA5: mapped = GLYPH_UKR_G_CAP;  break;
            default: break;
        }
        if (g_cyr_cells[mapped].defined) {
            out = g_cyr_cells[mapped];
            return true;
        }
    }

    // Native FONT.BIN formula from 0x80020ACC:
    const uint32_t font_base_ptr = psx_mod_read_word(0x8005BB48u);
    if ((font_base_ptr & 0x1FFFFFFFu) >= 0x00200000u || font_base_ptr == 0) {
        out = HostGlyphCell{};
        out.defined = 1;
        out.ink_w = 4;
        out.advance = 5;
        return false;
    }
    const uint32_t sheet_base = font_base_ptr + 0x40u;
    uint32_t v1 = ch;
    if (static_cast<uint8_t>(ch + 0x4Fu) < 4u) { // 0xB1..0xB4: {TRI},{CIR},{CRS},{SQR}
        const int pstyle = tapc_qol_get_pad_style();
        if (pstyle == TAPC_PAD_STYLE_XBOX) {
            static const uint8_t kXbox[4] = {'Y', 'B', 'A', 'X'};
            v1 = kXbox[ch - 0xB1u];
        } else if (pstyle == TAPC_PAD_STYLE_NINTENDO) {
            static const uint8_t kNin[4] = {'X', 'A', 'B', 'Y'};
            v1 = kNin[ch - 0xB1u];
        } else if (pstyle == TAPC_PAD_STYLE_KEYBOARD) {
            static const uint8_t kKb[4] = {'C', 'X', 'Z', 'V'};
            v1 = kKb[ch - 0xB1u];
        } else {
            v1 = static_cast<uint32_t>(ch - 0x31u) & 0xFFu;
        }
    }
    int32_t v0 = static_cast<int32_t>(v1) - 32;
    int32_t a0 = (v0 >= 0) ? v0 : static_cast<int32_t>(v1) + 95;
    a0 = v0 - ((a0 >> 7) << 7);
    const uint32_t row = (static_cast<uint32_t>(a0) & 0xFFu) >> 4u;
    const uint32_t col = static_cast<uint32_t>(a0) & 0x0Fu;
    const uint32_t cell_va = sheet_base + row * 576u + col * 3u;

    out = HostGlyphCell{};
    out.defined = 1;
    int min_x = 6, max_x = -1;
    for (uint32_t y = 0; y < 12u; ++y) {
        const uint8_t b0 = psx_mod_read_byte(cell_va + y * 48u + 0u);
        const uint8_t b1 = psx_mod_read_byte(cell_va + y * 48u + 1u);
        const uint8_t b2 = psx_mod_read_byte(cell_va + y * 48u + 2u);
        out.px[y][0] = b0 & 0x0Fu;
        out.px[y][1] = (b0 >> 4) & 0x0Fu;
        out.px[y][2] = b1 & 0x0Fu;
        out.px[y][3] = (b1 >> 4) & 0x0Fu;
        out.px[y][4] = b2 & 0x0Fu;
        out.px[y][5] = (b2 >> 4) & 0x0Fu;
        for (int x = 0; x < 6; ++x) {
            if (out.px[y][x]) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
            }
        }
    }
    if (ch >= 0xB1u && ch <= 0xB4u) {
        out.x_min = 0;
        out.ink_w = 6;
        out.advance = 6;
    } else if (ch >= '0' && ch <= '9') {
        out.x_min = 0;
        out.ink_w = 6;
        out.advance = 6;
    } else if (max_x >= min_x) {
        out.x_min = static_cast<uint8_t>(min_x);
        out.ink_w = static_cast<uint8_t>(max_x - min_x + 1);
        out.advance = static_cast<uint8_t>(out.ink_w + 1);
    } else {
        out.x_min = 0;
        out.ink_w = 0;
        out.advance = 3;
    }
    return true;
}

static int measure_vwf_line_px(const uint8_t* bytes, size_t len) {
    size_t sp_start = 0;
    while (sp_start + 1 < len && bytes[sp_start] == '@' && (bytes[sp_start + 1] & 0x80u) == 0u) {
        sp_start += 2;
    }
    size_t sp_end = sp_start;
    while (sp_end < len && bytes[sp_end] == ' ') ++sp_end;
    const size_t lead_sp = sp_end - sp_start;
    const bool grid_lead = (lead_sp >= 2u);
    const int lead_sp_px = (lead_sp == 2u) ? 8 : 6;

    int px = 0;
    for (size_t i = 0; i < len;) {
        const uint8_t c = bytes[i];
        if (c == 0 || c == '\n') break;
        if (c == '@' && i + 1 < len) {
            const uint8_t tag = bytes[i + 1];
            if ((tag & 0x80u) != 0u) {
                const int target_px = static_cast<int>(tag & 0x7Fu) * 2;
                px = std::max(px, target_px);
            }
            i += 2;
            continue;
        }
        if (c == ' ' && grid_lead && i >= sp_start && i < sp_end) {
            px += lead_sp_px;
            ++i;
            continue;
        }
        uint32_t ucp = 0;
        if (decode_esc_unicode(bytes, len, i, ucp)) {
            HostGlyphCell hc;
            fetch_unicode_glyph_cell(ucp, hc);
            px += hc.advance;
            i += 4;
            continue;
        }
        HostGlyphCell hc;
        fetch_any_glyph_cell(c, hc);
        px += hc.advance;
        ++i;
    }
    return px > 0 ? (px - 1) : 0;
}

static uint32_t count_visible_fixed_cols(const uint8_t* bytes, size_t len) {
    uint32_t max_cols = 0;
    uint32_t cur_cols = 0;
    for (size_t i = 0; i < len;) {
        const uint8_t c = bytes[i];
        if (c == 0) break;
        if (c == '\n') {
            if (cur_cols > max_cols) max_cols = cur_cols;
            cur_cols = 0;
            ++i;
            continue;
        }
        if (c == '@' && i + 1 < len) {
            i += 2;
            continue;
        }
        ++cur_cols;
        ++i;
    }
    if (cur_cols > max_cols) max_cols = cur_cols;
    return max_cols;
}

// ---------------------------------------------------------------------------
// Override 1: 0x80020ACC (FT_GetGlyphCellAddr)
// ---------------------------------------------------------------------------
static std::atomic<uint64_t> g_glyph_override_hits{0};

static int override_ft_get_glyph(CPUState* cpu) {
    const uint8_t ch = static_cast<uint8_t>(cpu->gpr[4] & 0xFFu);
    if (ch >= 0xB1u && ch <= 0xB4u) {
        const int pstyle = tapc_qol_get_pad_style();
        if (pstyle == TAPC_PAD_STYLE_XBOX) {
            static const uint8_t kXbox[4] = {'Y', 'B', 'A', 'X'};
            cpu->gpr[4] = kXbox[ch - 0xB1u];
        } else if (pstyle == TAPC_PAD_STYLE_NINTENDO) {
            static const uint8_t kNin[4] = {'X', 'A', 'B', 'Y'};
            cpu->gpr[4] = kNin[ch - 0xB1u];
        } else if (pstyle == TAPC_PAD_STYLE_KEYBOARD) {
            static const uint8_t kKb[4] = {'C', 'X', 'Z', 'V'};
            cpu->gpr[4] = kKb[ch - 0xB1u];
        }
        return 0;
    }
    if (ch < 0x80u) {
        return 0;
    }
    ensure_guest_arenas_initialized();
    uint8_t mapped = ch;
    switch (ch) {
        case 0xA8: mapped = GLYPH_RU_YO_CAP;  break;
        case 0xB8: mapped = GLYPH_RU_YO_SML;  break;
        case 0xAA: mapped = GLYPH_UKR_YE_CAP; break;
        case 0xBA: mapped = GLYPH_UKR_YE_SML; break;
        case 0xAF: mapped = GLYPH_UKR_YI_CAP; break;
        case 0xBF: mapped = GLYPH_UKR_YI_SML; break;
        case 0xA5: mapped = GLYPH_UKR_G_CAP;  break;
        default: break;
    }
    if (g_cyrillic_sheet_va == 0 || !g_glyph_defined[mapped]) {
        return 0;
    }
    const uint32_t idx = static_cast<uint32_t>(mapped - 0x80u);
    const uint32_t col = idx & 15u;
    const uint32_t row = idx >> 4u;
    cpu->gpr[2] = g_cyrillic_sheet_va + row * (12u * 48u) + col * 3u;
    psx_advance_cycles(28u);
    g_glyph_override_hits.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

// ---------------------------------------------------------------------------
// Translation Table Loader (.toml + .tsv with hot-reload) & Live Capture
// ---------------------------------------------------------------------------
struct TransPair {
    std::string en;
    std::array<std::string, kTapcLangCount - 1> tr; // 0=ru, 1=uk, 2=fr, 3=de, 4=it, 5=es, 6=pl, 7=zh_tw, 8=zh_cn, 9=ko
};

static std::mutex g_trans_mtx;
static std::unordered_map<uint64_t, TransPair> g_trans_by_hash;
static std::unordered_map<uint64_t, std::string> g_live_captured;
static std::chrono::steady_clock::time_point g_last_reload_check{};
static uint64_t g_last_dir_signature = 0;
static std::atomic<uint64_t> g_string_sub_hits{0};
static std::atomic<uint64_t> g_string_seen_calls{0};
static std::atomic<uint64_t> g_vwf_raster_calls{0};
static std::atomic<uint64_t> g_tex_swap_hits{0};

static std::string unescape_string(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char nx = s[++i];
            if (nx == 'n') out.push_back('\n');
            else if (nx == 'r') out.push_back('\r');
            else if (nx == 't') out.push_back('\t');
            else if (nx == '"') out.push_back('"');
            else if (nx == '\\') out.push_back('\\');
            else { out.push_back('\\'); out.push_back(nx); }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

static std::string trim_ascii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static std::vector<fs::path> candidate_roots() {
    std::vector<fs::path> roots;
    const char* proj = text_xlate_project_root();
    if (proj && *proj) roots.emplace_back(proj);
    const char* base = SDL_GetBasePath();
    if (base && *base) {
        fs::path bp(base);
        roots.push_back(bp);
        if (bp.has_parent_path()) roots.push_back(bp.parent_path());
    }
    std::error_code ec;
    roots.push_back(fs::current_path(ec));
    return roots;
}

static void insert_translation_lang(const std::string& hash_hex,
                                    const std::string& en,
                                    int lang_id,
                                    const std::string& val) {
    if (lang_id <= 0 || lang_id >= kTapcLangCount || val.empty()) return;
    const int ti = lang_id - 1;
    const std::string raw_en = decode_button_tokens_raw(en);
    uint64_t h = 0;
    if (hash_hex.size() == 16) {
        char* endp = nullptr;
        h = std::strtoull(hash_hex.c_str(), &endp, 16);
        if (!endp || *endp != '\0') h = 0;
    }
    if (h == 0 && !raw_en.empty()) {
        h = fnv1a_64_str(raw_en);
    }
    if (h != 0) {
        auto& dst = g_trans_by_hash[h];
        if (!en.empty()) dst.en = en;
        dst.tr[ti] = val;
    }
    if (!raw_en.empty()) {
        const uint64_t h_exact = fnv1a_64_str(raw_en);
        auto& dst2 = g_trans_by_hash[h_exact];
        if (dst2.en.empty()) dst2.en = en;
        dst2.tr[ti] = val;
    }
}

static void insert_translation_entry(const std::string& hash_hex,
                                     const std::string& en,
                                     const std::string& ru,
                                     const std::string& uk) {
    if (!ru.empty()) insert_translation_lang(hash_hex, en, 1, ru);
    if (!uk.empty()) insert_translation_lang(hash_hex, en, 2, uk);
}

static void seed_builtin_party_names_locked() {
    struct BuiltinName { const char* en; const char* ru; const char* uk; };
    static const BuiltinName kNames[] = {
        {"Meis",     "Мейс",             "Мейс"},
        {"Sodina",   "Содина",           "Содіна"},
        {"Muza",     "Муза",             "Муза"},
        {"Wyna",     "Вайна",            "Вайна"},
        {"Soushi",   "Соуши",            "Соуші"},
        {"Kyleen",   "Кайлин",           "Кайлін"},
        {"Nelsha",   "Нельша",           "Нельша"},
        {"Jyabil",   "Джабил",           "Джабіл"},
        {"Schmidt",  "Шмидт",            "Шмідт"},
        {"EXIT GAME","ВЫХОД ИЗ ИГРЫ",    "ВИХІД З ГРИ"},
        {"Remove",   "Снять",            "Зняти"},
        {"EARTH",    "ЗЕМЛЯ",            "ЗЕМЛЯ"},
        {"WIND",     "ВЕТЕР",            "ВІТЕР"},
        {"WATER",    "ВОДА",             "ВОДА"},
        {"FIRE",     "ОГОНЬ",            "ВОГОНЬ"},
        {"DARK",     "ТЬМА",             "ТЕМРЯВА"},
        {"LIGHT",    "СВЕТ",             "СВІТЛО"},
        {"MATTER",   "МАТЕРИЯ",          "МАТЕРІЯ"},
        {"SLOW 1 2 3 4 5 FAST",
         "МЕДЛ{TAB:28}1{TAB:40}2{TAB:52}3{TAB:64}4{TAB:76}5{TAB:88}БЫСТР.",
         "ПОВІЛ{TAB:28}1{TAB:40}2{TAB:52}3{TAB:64}4{TAB:76}5{TAB:88}ШВИД."},
        {"STEREO      MONO",
         "{TAB:8}СТЕРЕО{TAB:72}МОНО",
         "{TAB:8}СТЕРЕО{TAB:72}МОНО"},
        {"ON          OFF",
         "{TAB:8}ВКЛ.{TAB:78}ВЫКЛ.",
         "{TAB:4}УВІМК.{TAB:78}ВИМК."},
    };
    for (const auto& n : kNames) {
        const uint64_t h = fnv1a_64_str(n.en);
        auto& dst = g_trans_by_hash[h];
        if (dst.en.empty()) dst.en = n.en;
        dst.tr[0] = n.ru;
        dst.tr[1] = n.uk;
    }
}

static void parse_toml_translations_file(const fs::path& p) {
    std::ifstream fp(p, std::ios::binary);
    if (!fp) return;
    std::string content((std::istreambuf_iterator<char>(fp)), std::istreambuf_iterator<char>());
    if (content.size() >= 3 &&
        static_cast<uint8_t>(content[0]) == 0xEF &&
        static_cast<uint8_t>(content[1]) == 0xBB &&
        static_cast<uint8_t>(content[2]) == 0xBF) {
        content.erase(0, 3);
    }
    std::istringstream iss(content);
    std::string line;
    bool in_string_block = false;
    std::string cur_hash, cur_en, cur_ru, cur_uk;

    auto flush_block = [&]() {
        if (in_string_block) {
            insert_translation_entry(cur_hash, cur_en, cur_ru, cur_uk);
        }
        cur_hash.clear(); cur_en.clear(); cur_ru.clear(); cur_uk.clear();
    };

    while (std::getline(iss, line)) {
        std::string t = trim_ascii(line);
        if (t.empty() || t[0] == '#') continue;
        if (t == "[[string]]") {
            flush_block();
            in_string_block = true;
            continue;
        }
        if (t[0] == '[') {
            flush_block();
            in_string_block = false;
            continue;
        }
        if (!in_string_block) continue;
        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim_ascii(t.substr(0, eq));
        std::string val = trim_ascii(t.substr(eq + 1));
        if (val.size() >= 2 && val.front() == '"') {
            size_t endq = 1;
            while (endq < val.size()) {
                if (val[endq] == '\\') { endq += 2; continue; }
                if (val[endq] == '"') break;
                ++endq;
            }
            std::string parsed = unescape_string(val.substr(1, endq - 1));
            if (key == "hash") cur_hash = parsed;
            else if (key == "en") cur_en = parsed;
            else if (key == "ru") cur_ru = parsed;
            else if (key == "uk") cur_uk = parsed;
        }
    }
    flush_block();
}

static void parse_tsv_translations_file(const fs::path& p) {
    std::ifstream fp(p, std::ios::binary);
    if (!fp) return;
    std::string header;
    if (!std::getline(fp, header)) return;
    if (header.size() >= 3 &&
        static_cast<uint8_t>(header[0]) == 0xEF &&
        static_cast<uint8_t>(header[1]) == 0xBB &&
        static_cast<uint8_t>(header[2]) == 0xBF) {
        header.erase(0, 3);
    }
    auto split_tab = [](const std::string& row) {
        std::vector<std::string> cols;
        size_t start = 0;
        while (true) {
            size_t tab = row.find('\t', start);
            if (tab == std::string::npos) {
                std::string last = row.substr(start);
                if (!last.empty() && last.back() == '\r') last.pop_back();
                cols.push_back(std::move(last));
                break;
            }
            cols.push_back(row.substr(start, tab - start));
            start = tab + 1;
        }
        return cols;
    };
    const auto hcols = split_tab(header);
    int idx_hash = -1, idx_en = -1;
    std::array<int, kTapcLangCount - 1> idx_lang;
    idx_lang.fill(-1);
    bool any_lang_col = false;
    for (size_t i = 0; i < hcols.size(); ++i) {
        std::string k = trim_ascii(hcols[i]);
        if (k == "hash") idx_hash = static_cast<int>(i);
        else if (k == "en") idx_en = static_cast<int>(i);
        else {
            const int lid = tapc_lang_code_to_id(k.c_str());
            if (lid > 0) {
                idx_lang[lid - 1] = static_cast<int>(i);
                any_lang_col = true;
            }
        }
    }
    if (!any_lang_col) return;

    std::string line;
    while (std::getline(fp, line)) {
        if (line.empty()) continue;
        const auto cols = split_tab(line);
        auto get_col = [&](int idx) -> std::string {
            if (idx < 0 || static_cast<size_t>(idx) >= cols.size()) return "";
            return unescape_string(cols[static_cast<size_t>(idx)]);
        };
        const std::string h_str = get_col(idx_hash);
        const std::string en_str = get_col(idx_en);
        for (int ti = 0; ti < kTapcLangCount - 1; ++ti) {
            if (idx_lang[ti] >= 0) {
                const std::string v = get_col(idx_lang[ti]);
                if (!v.empty()) insert_translation_lang(h_str, en_str, ti + 1, v);
            }
        }
    }
}

static void maybe_reload_translations_locked(bool force = false) {
#ifdef __ANDROID__
    /* Avoid periodic Android FUSE directory scans on SDLThread during cutscenes. */
    if (!force && !g_trans_by_hash.empty()) {
        return;
    }
#endif
    const auto now = std::chrono::steady_clock::now();
    if (!force && g_last_reload_check.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - g_last_reload_check).count() < 1500) {
        return;
    }
    g_last_reload_check = now;

    uint64_t sig = 1469598103934665603ULL;
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& root : candidate_roots()) {
        fs::path tdir = root / "translations";
        if (!fs::is_directory(tdir, ec)) continue;
        for (const auto& ent : fs::directory_iterator(tdir, ec)) {
            if (!ent.is_regular_file(ec)) continue;
            auto ext = ent.path().extension().string();
            if (ext != ".toml" && ext != ".tsv") continue;
            files.push_back(ent.path());
            const auto wt = ent.last_write_time(ec).time_since_epoch().count();
            const auto sz = ent.file_size(ec);
            sig ^= static_cast<uint64_t>(wt) + (sz << 1);
            sig *= 1099511628211ULL;
        }
        if (!files.empty()) break;
    }
    std::sort(files.begin(), files.end());
    if (!force && sig == g_last_dir_signature && !g_trans_by_hash.empty()) {
        return;
    }
    g_last_dir_signature = sig;
    g_trans_by_hash.clear();
    seed_builtin_party_names_locked();
    for (const auto& f : files) {
        if (f.extension() == ".toml") parse_toml_translations_file(f);
    }
    for (const auto& f : files) {
        if (f.extension() == ".tsv") parse_tsv_translations_file(f);
    }
}

static std::string lookup_ui_phrase(const char* en_key, const char* lang) {
    const int lid = tapc_lang_code_to_id(lang);
    if (lid <= 0) return en_key;
    std::lock_guard<std::mutex> lk(g_trans_mtx);
    maybe_reload_translations_locked();
    const uint64_t h = fnv1a_64_str(en_key);
    auto it = g_trans_by_hash.find(h);
    if (it != g_trans_by_hash.end() && !it->second.tr[lid - 1].empty()) {
        return it->second.tr[lid - 1];
    }
    return en_key;
}

static inline bool is_valid_guest_data_ptr(uint32_t va) {
    if (va == 0) return false;
    const uint32_t phys = va & 0x1FFFFFFFu;
    return (phys < 0x00800000u) ||
           (phys >= 0x1F800000u && phys < 0x1F800400u) ||
           ((va >> 24) == 0x9Fu);
}

static bool read_guest_printable_string(uint32_t str_va, char* raw_buf, size_t cap, size_t& out_len) {
    out_len = 0;
    if ((str_va >> 24) == 0x9Fu || !is_valid_guest_data_ptr(str_va)) {
        return false;
    }
    while (out_len + 1 < cap) {
        const uint8_t b = psx_mod_read_byte(str_va + static_cast<uint32_t>(out_len));
        if (b == 0) return out_len >= 1;
        if (b != 0x0A && (b < 0x20 || b > 0x7E) && !(b >= 0xB1 && b <= 0xB4)) {
            return false;
        }
        raw_buf[out_len++] = static_cast<char>(b);
    }
    return false;
}

static std::string lookup_single_line_locked(const char* raw_buf, size_t len, int lang_id) {
    if (len == 0 || lang_id <= 0 || lang_id >= kTapcLangCount) return "";
    const int ti = lang_id - 1;
    const uint64_t h = fnv1a_64(reinterpret_cast<const uint8_t*>(raw_buf), len);
    auto it = g_trans_by_hash.find(h);
    if (it != g_trans_by_hash.end()) {
        const std::string& res = it->second.tr[ti];
        if (!res.empty()) return res;
    }

    // Trim BOTH leading and trailing ASCII spaces (covers "%11s" right-aligned strings
    // like "   M. Sword" / "      LIGHT", padded names like "Meis   ", etc.)
    size_t a = 0, b = len;
    while (a < b && raw_buf[a] == ' ') ++a;
    while (b > a && raw_buf[b - 1] == ' ') --b;
    if (b > a && (a > 0 || b < len)) {
        const uint64_t ht = fnv1a_64(reinterpret_cast<const uint8_t*>(raw_buf + a), b - a);
        auto it2 = g_trans_by_hash.find(ht);
        if (it2 != g_trans_by_hash.end()) {
            const std::string& tr = it2->second.tr[ti];
            if (!tr.empty()) {
                const size_t lead_sp  = a;
                const size_t trail_sp = len - b;
                if (lead_sp >= 2 && trail_sp == 0) {
                    // Right-aligned status/stat field (e.g. "   M. Sword", "      LIGHT"):
                    // align right edge to the original `len * 6` pixel column!
                    const std::string gb = utf8_to_game_bytes(tr);
                    const int tr_px = measure_vwf_line_px(
                        reinterpret_cast<const uint8_t*>(gb.data()), gb.size());
                    const int field_px = static_cast<int>(len) * 6;
                    const int pad_px = std::max(0, field_px - tr_px - 2);
                    if (pad_px >= 4) {
                        return "{TAB:" + std::to_string(pad_px) + "}" + tr;
                    }
                    return tr;
                }
                if (lead_sp >= 1) {
                    return std::string(lead_sp, ' ') + tr;
                }
                return tr;
            }
        }
    }

    // Compositional item/spell/stat row: "<LeftName>   <RightNum>" (e.g. "Potion            2")
    if (b > a + 3) {
        size_t r_start = b;
        while (r_start > a && raw_buf[r_start - 1] != ' ') --r_start;
        if (r_start > a + 2 && r_start < b) {
            bool right_is_num = true;
            for (size_t k = r_start; k < b; ++k) {
                const char ch = raw_buf[k];
                if (!((ch >= '0' && ch <= '9') || ch == '/' || ch == ':' || ch == '+' || ch == '-' || ch == '%')) {
                    right_is_num = false;
                    break;
                }
            }
            size_t l_end = r_start;
            while (l_end > a && raw_buf[l_end - 1] == ' ') --l_end;
            if (right_is_num && (r_start - l_end) >= 2 && l_end > a) {
                const uint64_t hl = fnv1a_64(reinterpret_cast<const uint8_t*>(raw_buf + a), l_end - a);
                auto itl = g_trans_by_hash.find(hl);
                if (itl != g_trans_by_hash.end()) {
                    const std::string& ltr = itl->second.tr[ti];
                    if (!ltr.empty()) {
                        const std::string prefix = (a > 0) ? std::string(a, ' ') : "";
                        const int target_px = static_cast<int>(r_start) * 6;
                        return prefix + ltr + "{TAB:" + std::to_string(target_px) + "}" +
                               std::string(raw_buf + r_start, b - r_start);
                    }
                }
            }
        }
    }
    return "";
}

static std::string lookup_guest_translation(const char* raw_buf, size_t len, const char* lang_buf, bool record_capture) {
    if (len == 0) return "";
    uint64_t h = fnv1a_64(reinterpret_cast<const uint8_t*>(raw_buf), len);
    std::lock_guard<std::mutex> lk(g_trans_mtx);
    maybe_reload_translations_locked();
    if (record_capture && len >= 2 && g_live_captured.size() < 35000 && g_live_captured.find(h) == g_live_captured.end()) {
        g_live_captured.emplace(h, std::string(raw_buf, len));
    }
    const int lang_id = tapc_lang_code_to_id(lang_buf);
    if (lang_id <= 0) {
        return "";
    }

    std::string direct = lookup_single_line_locked(raw_buf, len, lang_id);
    if (!direct.empty()) {
        return direct;
    }

    // Fallback for dynamically `\n`-joined multi-row buffers (item/magic/status lists)
    std::string_view sv(raw_buf, len);
    if (sv.find('\n') != std::string_view::npos) {
        std::string rebuilt;
        bool any_hit = false;
        size_t pos = 0;
        while (pos <= len) {
            size_t nl = sv.find('\n', pos);
            size_t seg_len = (nl == std::string_view::npos) ? (len - pos) : (nl - pos);
            std::string sub = lookup_single_line_locked(raw_buf + pos, seg_len, lang_id);
            if (!sub.empty()) {
                any_hit = true;
                rebuilt += sub;
            } else {
                rebuilt.append(raw_buf + pos, seg_len);
            }
            if (nl == std::string_view::npos) break;
            rebuilt.push_back('\n');
            pos = nl + 1;
        }
        if (any_hit) return rebuilt;
    }
    return "";
}

// ---------------------------------------------------------------------------
// #S0..#S9 Slot Translation (`0x80021320` + live sync)
// ---------------------------------------------------------------------------
static void sync_string_slots_for_lang(const char* lang_buf) {
    ensure_guest_arenas_initialized();
    if (g_slot_arena_va == 0) return;
    const bool is_loc = tapc_is_localized_lang(lang_buf);
    for (uint32_t s = 0; s < 10u; ++s) {
        const uint32_t cur_va = psx_mod_read_word(0x8005BC08u + s * 4u);
        if (cur_va != 0 && (cur_va >> 24) != 0x9Fu) {
            g_orig_slot_va[s] = cur_va;
        }
        const uint32_t orig_va = g_orig_slot_va[s];
        if (orig_va == 0) continue;
        // Skip numeric formatting buffers [0x8005BB58 .. 0x8005BC08)
        if (orig_va >= 0x8005BB58u && orig_va < 0x8005BC08u) continue;
        if (!is_loc) {
            if ((cur_va >> 24) == 0x9Fu) {
                psx_mod_write_word(0x8005BC08u + s * 4u, orig_va);
            }
            continue;
        }
        char raw[128];
        size_t rlen = 0;
        if (read_guest_printable_string(orig_va, raw, sizeof(raw), rlen) && rlen >= 2) {
            const std::string tr = lookup_guest_translation(raw, rlen, lang_buf, false);
            if (!tr.empty()) {
                const std::string gb = utf8_to_game_bytes(tr);
                const uint32_t dst = g_slot_arena_va + s * 64u;
                const size_t n = std::min<size_t>(gb.size(), 62u);
                for (size_t i = 0; i < n; ++i) {
                    psx_mod_write_byte(dst + static_cast<uint32_t>(i), static_cast<uint8_t>(gb[i]));
                }
                psx_mod_write_byte(dst + static_cast<uint32_t>(n), 0u);
                psx_mod_write_word(0x8005BC08u + s * 4u, dst);
            }
        }
    }
}

static int override_ft_set_string_slot(CPUState* cpu) {
    const uint32_t slot = cpu->gpr[4];
    const uint32_t str_va = cpu->gpr[6];
    if (slot < 10u && str_va != 0 && (str_va >> 24) != 0x9Fu) {
        g_orig_slot_va[slot] = str_va;
    }
    func_override_call_original(cpu);
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (tapc_is_localized_lang(lang_buf)) {
        sync_string_slots_for_lang(lang_buf);
    }
    return 1;
}

// Expand `#S0..#S9` slots inside an encoded game-byte string for exact pixel measurement & wrapping
static std::string expand_slots_in_game_bytes(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '#' && i + 2 < s.size() && s[i + 1] == 'S' && s[i + 2] >= '0' && s[i + 2] <= '9') {
            const uint32_t slot = static_cast<uint32_t>(s[i + 2] - '0');
            const uint32_t ptr = psx_mod_read_word(0x8005BC08u + slot * 4u);
            if (ptr != 0) {
                for (size_t k = 0; k < 62; ++k) {
                    const uint8_t b = psx_mod_read_byte(ptr + static_cast<uint32_t>(k));
                    if (b == 0) break;
                    out.push_back(static_cast<char>(b));
                }
            }
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

// Multi-line word wrapper using exact VWF pixel width
static std::string wrap_encoded_multiline(const std::string& encoded, int max_px, int max_rows) {
    if (max_rows <= 1 || max_px < 48) return encoded;
    // Preserve explicit `{TAB:px}` tabular rows & numbered choice menus (`"  1. ..."`) without re-wrapping!
    for (size_t i = 0; i + 1 < encoded.size(); ++i) {
        if (encoded[i] == '@' && (static_cast<uint8_t>(encoded[i + 1]) & 0x80u) != 0u) {
            return encoded;
        }
    }
    if (encoded.size() >= 4 && encoded[0] == ' ' && encoded[1] == ' ') {
        return encoded;
    }
    std::vector<std::string> out_lines;
    size_t pos = 0;
    while (pos <= encoded.size() && static_cast<int>(out_lines.size()) < max_rows) {
        size_t nl = encoded.find('\n', pos);
        std::string para = (nl == std::string::npos) ? encoded.substr(pos) : encoded.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? (encoded.size() + 1) : (nl + 1);

        if (para.empty()) {
            out_lines.emplace_back("");
            continue;
        }
        // Check if paragraph fits in max_px
        std::string cur;
        size_t p = 0;
        while (p < para.size()) {
            // Find next word (preserving leading spaces on first word)
            size_t sp_end = p;
            while (sp_end < para.size() && para[sp_end] == ' ') ++sp_end;
            size_t w_end = sp_end;
            while (w_end < para.size() && para[w_end] != ' ') {
                if (para[w_end] == '@' && w_end + 1 < para.size()) w_end += 2;
                else ++w_end;
            }
            std::string chunk = cur.empty() ? para.substr(p, w_end - p) : para.substr(p, w_end - p);
            std::string candidate = cur + chunk;
            const std::string exp_cand = expand_slots_in_game_bytes(candidate);
            const int cand_px = measure_vwf_line_px(
                reinterpret_cast<const uint8_t*>(exp_cand.data()), exp_cand.size());
            if (!cur.empty() && cand_px > max_px && static_cast<int>(out_lines.size()) + 1 < max_rows) {
                out_lines.push_back(cur);
                // Strip leading spaces on wrapped continuation line
                cur = para.substr(sp_end, w_end - sp_end);
            } else {
                cur = std::move(candidate);
            }
            p = w_end;
        }
        if (static_cast<int>(out_lines.size()) < max_rows) {
            out_lines.push_back(cur);
        }
    }
    std::string joined;
    for (size_t i = 0; i < out_lines.size(); ++i) {
        if (i > 0) joined.push_back('\n');
        joined += out_lines[i];
    }
    return joined;
}

// ---------------------------------------------------------------------------
// Override 2: 0x8002030C (FT_StrLenVisible) — Exact Translated VWF Width!
// ---------------------------------------------------------------------------
static int override_ft_strlen_visible(CPUState* cpu) {
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (!tapc_is_localized_lang(lang_buf)) {
        return 0;
    }

    const uint32_t str_va = cpu->gpr[4];
    if (str_va == 0) {
        cpu->gpr[2] = 0;
        psx_advance_cycles(16u);
        return 1;
    }

    sync_string_slots_for_lang(lang_buf);

    std::string game_bytes;
    uint32_t orig_en_cols = 0;
    if ((str_va >> 24) == 0x9Fu) {
        for (size_t i = 0; i < 480; ++i) {
            const uint8_t b = psx_mod_read_byte(str_va + static_cast<uint32_t>(i));
            if (b == 0) break;
            game_bytes.push_back(static_cast<char>(b));
        }
    } else {
        char raw_buf[480];
        size_t len = 0;
        if (!read_guest_printable_string(str_va, raw_buf, sizeof(raw_buf), len)) {
            return 0;
        }
        const std::string exp_orig = expand_slots_in_game_bytes(std::string(raw_buf, len));
        orig_en_cols = count_visible_fixed_cols(
            reinterpret_cast<const uint8_t*>(exp_orig.data()), exp_orig.size());
        const std::string tr = lookup_guest_translation(raw_buf, len, lang_buf, true);
        if (!tr.empty()) {
            game_bytes = utf8_to_game_bytes(tr);
        } else {
            game_bytes.assign(raw_buf, len);
        }
    }

    const std::string expanded = expand_slots_in_game_bytes(game_bytes);
    int max_line_px = 0;
    size_t start = 0;
    while (start <= expanded.size()) {
        size_t nl = expanded.find('\n', start);
        size_t seg_len = (nl == std::string::npos) ? (expanded.size() - start) : (nl - start);
        int lpx = measure_vwf_line_px(reinterpret_cast<const uint8_t*>(expanded.data() + start), seg_len);
        if (lpx > max_line_px) max_line_px = lpx;
        if (nl == std::string::npos) break;
        start = nl + 1;
    }

    // Add +2px right margin (+10px for MAP.BIN speaker name window at `ra == 0x8007FC2C`
    // so speaker names like `Горничная 2` have clean breathing room inside the speaker frame!)
    const int margin_px = (cpu->gpr[31] == 0x8007FC2Cu) ? 10 : 2;
    const int clamped_px = (max_line_px > 0) ? std::min(max_line_px + margin_px, 246) : 0;
    uint32_t cols_equiv = (clamped_px > 0) ? static_cast<uint32_t>((clamped_px + 5) / 6) : 0u;
    // In MAP.BIN 3-line dialogue body setup (`0x8007FB18`, ra == `0x8007FB20`), preserve at least
    // the original English typewriter step count so frame-timed cutscene `fn1` callbacks
    // (such as Kant Village msg 10 at frame 187 resetting `0x8009A31C` -> `-1`) never fire late!
    if (cpu->gpr[31] == 0x8007FB20u && orig_en_cols > cols_equiv) {
        cols_equiv = std::min<uint32_t>(41u, orig_en_cols);
    }
    cpu->gpr[2] = cols_equiv;
    psx_advance_cycles(40u);
    return 1;
}

// ---------------------------------------------------------------------------
// Override 3: 0x800203D8 (FT_ParseLine) — Allow Full VWF Line Into 224B Buffer
// ---------------------------------------------------------------------------
static int override_ft_parse_line(CPUState* cpu) {
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (!tapc_is_localized_lang(lang_buf)) {
        return 0;
    }
    // In 0x800205D8, `v0` (gpr[2]) holds `sp + 16` (`s0` — on PS1 Scratchpad `0x1F8003xx`!),
    // where `12(s0)` is `max_cols`. Raising `12(s0)` to 192 prevents vanilla FT_ParseLine
    // from truncating a VWF/condensed line at `rect.w / 6` chars!
    const uint32_t state_va = cpu->gpr[2];
    if (is_valid_guest_data_ptr(state_va)) {
        const int32_t cur_max = static_cast<int32_t>(psx_mod_read_word(state_va + 12u));
        if (cur_max > 0 && cur_max < 192) {
            psx_mod_write_word(state_va + 12u, 192u);
        }
    }
    return 0; // Run original FT_ParseLine with raised column ceiling
}

// ---------------------------------------------------------------------------
// Override 4: 0x80020B50 (FT_RasterizeToVRAM) — VWF + Dynamic Auto-Condense!
// ---------------------------------------------------------------------------
static int override_ft_rasterize_vram(CPUState* cpu) {
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (!tapc_is_localized_lang(lang_buf)) {
        return 0;
    }

    const uint32_t line_va    = cpu->gpr[4]; // a0: NUL-terminated line buffer (0x8005B3F8)
    const uint32_t vram_xy_va = cpu->gpr[5]; // a1: int32_t[2] {vram_x, vram_y} (0x8005B3E8)
    const int32_t  rect_w_arg = static_cast<int16_t>(cpu->gpr[6] & 0xFFFFu); // a2: rect.w in px

    const uint8_t bpp = psx_mod_read_byte(0x8005B4FCu);
    const int16_t glyph_h = static_cast<int16_t>(psx_mod_read_half(0x8005B4FAu));
    if (bpp != 4u || glyph_h != 12) {
        return 0; // Non-standard font mode -> fallback to original
    }

    uint8_t line_bytes[240];
    size_t line_len = 0;
    while (line_len < sizeof(line_bytes) - 1) {
        const uint8_t b = psx_mod_read_byte(line_va + static_cast<uint32_t>(line_len));
        if (b == 0) break;
        line_bytes[line_len++] = b;
    }

    // Clear 0x8005B548 (1536 bytes = 12 rows x 128 bytes = 256 4bpp pixels wide)
    constexpr uint32_t kLineBufVa = 0x8005B548u;
    const int32_t max_tex_w = std::clamp<int32_t>(rect_w_arg > 0 ? rect_w_arg : 248, 8, 252);
    const int32_t row_stride_bytes = (((max_tex_w + 3) >> 2) * 2); // aligned to 16-bit VRAM words!
    if (row_stride_bytes <= 0 || row_stride_bytes > 128) {
        return 0;
    }

    // Render into clean host scanline canvas first (uncondensed up to 768px)
    uint8_t raw_canvas[12][768] = {};
    uint32_t color_off = psx_mod_read_word(0x8004EA14u);
    int cur_x = 0;
    int seg_start_x = 0;

    size_t sp_start = 0;
    while (sp_start + 1 < line_len && line_bytes[sp_start] == '@' && (line_bytes[sp_start + 1] & 0x80u) == 0u) {
        sp_start += 2;
    }
    size_t sp_end = sp_start;
    while (sp_end < line_len && line_bytes[sp_end] == ' ') ++sp_end;
    const size_t lead_sp = sp_end - sp_start;
    const bool grid_lead = (lead_sp >= 2u);
    const int lead_sp_px = (lead_sp == 2u) ? 8 : 6;

    for (size_t i = 0; i < line_len;) {
        const uint8_t c = line_bytes[i];
        if (c == '@' && i + 1 < line_len) {
            const uint8_t tag = line_bytes[i + 1];
            if ((tag & 0x80u) != 0u) {
                const int target_px = static_cast<int>(tag & 0x7Fu) * 2;
                // If preceding column text overflowed into target_px, condense `[seg_start_x .. cur_x)`
                // cleanly into `[seg_start_x .. target_px - 2)` so adjacent options never collide!
                const int avail_end = target_px - 2;
                if (cur_x > avail_end && avail_end > seg_start_x + 4) {
                    const int src_w = cur_x - seg_start_x;
                    const int dst_w = avail_end - seg_start_x;
                    uint8_t seg_tmp[12][256] = {};
                    for (int y = 0; y < 12; ++y) {
                        for (int tx = 0; tx < dst_w && tx < 256; ++tx) {
                            const int sx0 = (tx * src_w) / dst_w;
                            const int sx1 = std::max(sx0 + 1, ((tx + 1) * src_w) / dst_w);
                            uint8_t best = 0;
                            for (int sx = sx0; sx < sx1 && (seg_start_x + sx) < cur_x; ++sx) {
                                if (raw_canvas[y][seg_start_x + sx] != 0) {
                                    best = raw_canvas[y][seg_start_x + sx];
                                    break;
                                }
                            }
                            seg_tmp[y][tx] = best;
                        }
                        std::memset(&raw_canvas[y][seg_start_x], 0, static_cast<size_t>(cur_x - seg_start_x));
                        std::memcpy(&raw_canvas[y][seg_start_x], seg_tmp[y], static_cast<size_t>(std::min(dst_w, 256)));
                    }
                }
                cur_x = std::clamp(target_px, 0, 756);
                seg_start_x = cur_x;
            } else if (tag >= '0' && tag <= '4') {
                color_off = static_cast<uint32_t>(tag - '0') * 3u;
                psx_mod_write_word(0x8004EA14u, color_off);
            } else if (tag == 'd') {
                const uint8_t def_c = psx_mod_read_byte(0x8005B524u);
                color_off = static_cast<uint32_t>(def_c) * 3u;
                psx_mod_write_word(0x8004EA14u, color_off);
            }
            i += 2;
            continue;
        }
        if (c == ' ' && grid_lead && i >= sp_start && i < sp_end) {
            cur_x = std::min(756, cur_x + lead_sp_px);
            seg_start_x = cur_x;
            ++i;
            continue;
        }
        HostGlyphCell hc;
        uint32_t ucp = 0;
        if (decode_esc_unicode(line_bytes, line_len, i, ucp)) {
            fetch_unicode_glyph_cell(ucp, hc);
            i += 4;
        } else {
            fetch_any_glyph_cell(c, hc);
            ++i;
        }
        if (cur_x + hc.advance >= 760) break;
        for (int y = 0; y < 12; ++y) {
            for (int gx = 0; gx < hc.ink_w; ++gx) {
                const uint8_t src_px = hc.px[y][hc.x_min + gx];
                if (src_px != 0) {
                    raw_canvas[y][cur_x + gx] = static_cast<uint8_t>((src_px + color_off) & 0x0Fu);
                }
            }
        }
        cur_x += hc.advance;
    }

    const int used_px = (cur_x > 0) ? (cur_x - 1) : 0;
    uint8_t final_canvas[12][256] = {};

    if (used_px <= max_tex_w) {
        for (int y = 0; y < 12; ++y) {
            std::memcpy(final_canvas[y], raw_canvas[y], static_cast<size_t>(used_px));
        }
    } else {
        // Dynamic Auto-Condense: max-luminance resampling so every stroke stays crisp & legible
        // inside `max_tex_w` without ever dropping words at the end of a long line!
        for (int y = 0; y < 12; ++y) {
            for (int tx = 0; tx < max_tex_w; ++tx) {
                const int sx0 = (tx * used_px) / max_tex_w;
                const int sx1 = std::max(sx0 + 1, ((tx + 1) * used_px) / max_tex_w);
                uint8_t best = 0;
                for (int sx = sx0; sx < sx1 && sx < used_px; ++sx) {
                    if (raw_canvas[y][sx] != 0) {
                        best = raw_canvas[y][sx];
                        break;
                    }
                }
                final_canvas[y][tx] = best;
            }
        }
    }

    // Pack 4bpp nibbles into guest `0x8005B548` with exact `row_stride_bytes` stride
    for (int y = 0; y < 12; ++y) {
        const uint32_t dst_row = kLineBufVa + static_cast<uint32_t>(y * row_stride_bytes);
        for (int bx = 0; bx < row_stride_bytes; ++bx) {
            const uint8_t lo = final_canvas[y][bx * 2 + 0] & 0x0Fu;
            const uint8_t hi = final_canvas[y][bx * 2 + 1] & 0x0Fu;
            psx_mod_write_byte(dst_row + static_cast<uint32_t>(bx), static_cast<uint8_t>(lo | (hi << 4)));
        }
    }

    // Populate `0x8005B4F0` RECT { x, y, w_words, h } and upload synchronously via psx_mod_psyq_load_image!
    const uint16_t vx = psx_mod_read_half(vram_xy_va + 0u);
    const uint16_t vy = psx_mod_read_half(vram_xy_va + 4u);
    const uint16_t vw = static_cast<uint16_t>(row_stride_bytes >> 1);
    const uint16_t vh = static_cast<uint16_t>(glyph_h);

    psx_mod_write_half(0x8005B4F0u + 0u, vx);
    psx_mod_write_half(0x8005B4F0u + 2u, vy);
    psx_mod_write_half(0x8005B4F0u + 4u, vw);
    psx_mod_write_half(0x8005B4F0u + 6u, vh);

    (void)psx_mod_psyq_load_image(vx, vy, vw, vh, kLineBufVa);
    psx_advance_cycles(120u);

    cpu->gpr[2] = 0;
    g_vwf_raster_calls.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

// ---------------------------------------------------------------------------
// Override 5: 0x800205D8 (FT_SetStringTexture) — Substitute + Multi-line Wrap
// ---------------------------------------------------------------------------
static int override_ft_set_string_texture(CPUState* cpu) {
    const uint32_t str_va  = cpu->gpr[4];
    const uint32_t rect_va = cpu->gpr[6];

    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    sync_string_slots_for_lang(lang_buf);

    char raw_buf[480];
    size_t len = 0;
    if (read_guest_printable_string(str_va, raw_buf, sizeof(raw_buf), len) && len >= 1) {
        g_string_seen_calls.fetch_add(1, std::memory_order_relaxed);
        tapc_trophies_on_game_string(raw_buf, len);
        const std::string chosen_utf8 = lookup_guest_translation(raw_buf, len, lang_buf, true);
        // Enable 100% HD Memory Card UI whenever STATUS.BIN displays Memory Card / Load / Save prompts
        if (std::strstr(raw_buf, "CHECKING MEMORY CARD") != nullptr) {
            tapc::hd_memcard_update_prompt(raw_buf, chosen_utf8.c_str(), lang_buf);
            // Turbo-accelerate the PS1 BIOS card-check wait loop (capped at 180 vblanks for safety)
            g_tapc_mc_checking_frames.store(180, std::memory_order_relaxed);
        } else if (std::strstr(raw_buf, "MEMORY CARD") != nullptr ||
            std::strstr(raw_buf, "Memory Card") != nullptr ||
            std::strstr(raw_buf, "SELECT A SLOT") != nullptr ||
            std::strstr(raw_buf, "WHICH FILE") != nullptr ||
            std::strstr(raw_buf, "LOAD THIS") != nullptr ||
            std::strstr(raw_buf, "SAVE TO") != nullptr ||
            std::strstr(raw_buf, "OVERWRITE") != nullptr ||
            std::strstr(raw_buf, "FORMAT") != nullptr ||
            std::strstr(raw_buf, "NO DATA") != nullptr ||
            std::strstr(raw_buf, "EMPTY FILE") != nullptr) {
            tapc::hd_memcard_update_prompt(raw_buf, chosen_utf8.c_str(), lang_buf);
            g_tapc_mc_checking_frames.store(0, std::memory_order_relaxed);
        } else {
            g_tapc_mc_checking_frames.store(0, std::memory_order_relaxed);
            // Any non-Memory-Card string (e.g. Camp/Dialogue/Battle) immediately hides the HD MemCard UI
            tapc::hd_memcard_set_active(false);
        }
        if (!chosen_utf8.empty()) {
            std::string game_bytes = utf8_to_game_bytes(chosen_utf8);

            // Check target box dimensions for multi-line word wrapping (rect_va may be on 0x1F800000 scratchpad!)
            int16_t rw = 0, rh = 0;
            int16_t orig_rect_w = 0, orig_rect_h = 0;
            const bool valid_rect = is_valid_guest_data_ptr(rect_va);
            if (valid_rect) {
                orig_rect_w = static_cast<int16_t>(psx_mod_read_half(rect_va + 4u));
                orig_rect_h = static_cast<int16_t>(psx_mod_read_half(rect_va + 6u));
                rw = orig_rect_w;
                rh = orig_rect_h;
            }
            const int16_t orig_def_rw = static_cast<int16_t>(psx_mod_read_half(0x8005B504u));
            const int16_t orig_def_rh = static_cast<int16_t>(psx_mod_read_half(0x8005B506u));
            if (rw <= 0 || rh <= 0) {
                rw = orig_def_rw;
                rh = orig_def_rh;
            }
            const int16_t gh = static_cast<int16_t>(psx_mod_read_half(0x8005B4FAu));
            const int16_t vs = static_cast<int16_t>(psx_mod_read_half(0x8005B508u));
            const int step_h = (gh > 0 ? gh : 12) + vs;
            const int max_rows = (step_h > 0) ? ((rh + vs) / step_h) : 1;
            bool patched_rw = false;
            const bool is_single_line = (game_bytes.find('\n') == std::string::npos);
            if (is_single_line && rw >= 48 && rw < 244) {
                // Single-line UI banners (e.g. `КАРТКА ПАМ'ЯТІ - СЛОТ 2` where STATUS.BIN sets
                // `0x8005B504 == 108` even inside a 2-row MemCard box): expand BOTH `0x8005B504`
                // and `rect.w/h` during `FT_SetStringTexture` so digit `2` is never clipped!
                const std::string exp_line = expand_slots_in_game_bytes(game_bytes);
                const int needed_px = measure_vwf_line_px(
                    reinterpret_cast<const uint8_t*>(exp_line.data()), exp_line.size()) + 8;
                if (needed_px > rw && needed_px <= 216) {
                    const int16_t new_rw = static_cast<int16_t>(std::min(244, (needed_px + 3) & ~3));
                    psx_mod_write_half(0x8005B504u, static_cast<uint16_t>(new_rw));
                    if (valid_rect) {
                        psx_mod_write_half(rect_va + 4u, static_cast<uint16_t>(new_rw));
                        psx_mod_write_half(rect_va + 6u, static_cast<uint16_t>(rh > 0 ? rh : 12));
                    }
                    rw = new_rw;
                    patched_rw = true;
                }
            }
            if (max_rows >= 2 && !patched_rw) {
                game_bytes = wrap_encoded_multiline(game_bytes, std::min<int>(rw, 246), max_rows);
            }

            const uint32_t scratch_va = write_guest_scratch_string(game_bytes);
            if (scratch_va != 0) {
                cpu->gpr[4] = scratch_va;
                g_string_sub_hits.fetch_add(1, std::memory_order_relaxed);
                func_override_call_original(cpu);
                if (patched_rw) {
                    psx_mod_write_half(0x8005B504u, static_cast<uint16_t>(orig_def_rw));
                    if (valid_rect) {
                        psx_mod_write_half(rect_va + 4u, static_cast<uint16_t>(orig_rect_w));
                        psx_mod_write_half(rect_va + 6u, static_cast<uint16_t>(orig_rect_h));
                    }
                }
                return 1;
            }
            if (patched_rw) {
                psx_mod_write_half(0x8005B504u, static_cast<uint16_t>(orig_def_rw));
                if (valid_rect) {
                    psx_mod_write_half(rect_va + 4u, static_cast<uint16_t>(orig_rect_w));
                    psx_mod_write_half(rect_va + 6u, static_cast<uint16_t>(orig_rect_h));
                }
            }
        }
    }
    return 0;
}

static void sync_live_uploaded_tex_if_lang_changed(CPUState* cpu);

// ---------------------------------------------------------------------------
// Override 6: 0x8002110C (FT_DrawSpritePolyFT4) — Dialogue Box Right-Edge Clamp
// ---------------------------------------------------------------------------
static int override_ft_draw_poly_ft4(CPUState* cpu) {
    sync_live_uploaded_tex_if_lang_changed(cpu);

    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (!tapc_is_localized_lang(lang_buf)) {
        return 0;
    }

    const uint32_t desc_va = cpu->gpr[4];
    if (!is_valid_guest_data_ptr(desc_va)) {
        return 0;
    }
    const int16_t x0 = static_cast<int16_t>(psx_mod_read_half(desc_va + 4u));
    const int16_t w  = static_cast<int16_t>(psx_mod_read_half(desc_va + 8u));
    if (w <= 0) {
        return 0;
    }

    // Standard dialogue box text starts at x0 = -120 and right inner frame is +132.
    // Clamp screen right edge while keeping full VRAM UV width!
    const int16_t max_right = (x0 >= -126 && x0 <= -96) ? 130 : 154;
    if (x0 + w <= max_right) {
        return 0;
    }

    // Let original build the POLY_FT4 in the primitive buffer, then adjust screen X1/X3!
    const uint32_t env_va = psx_mod_call_guest(cpu, 0x80017CF4u, cpu->gpr[31], 0u, 0u, 0u, 0u);
    const uint32_t prim_before = (env_va != 0) ? psx_mod_read_word(env_va + 120u) : 0u;

    func_override_call_original(cpu);

    if (prim_before != 0 && (prim_before & 0x1FFFFFFFu) < 0x00200000u) {
        // `0x800184DC` allocates the 40-byte POLY_FT4 at `prim_before`!
        if (psx_mod_read_byte(prim_before + 7u) == 0x2Cu) {
            psx_mod_write_half(prim_before + 16u, static_cast<uint16_t>(max_right));
            psx_mod_write_half(prim_before + 32u, static_cast<uint16_t>(max_right));
        }
    }
    return 1;
}

// ---------------------------------------------------------------------------
// Overrides 7..10: Host-Decompressed Localized `.TEX` Sprite Blocks (`ru` & `uk`)
// ---------------------------------------------------------------------------
// Keeps original `.TEX` untouched in real 2 MiB PS1 RAM so 8bpp sprites,
// 256-color CLUTs (e.g. Title Screen crossed swords & THOUSAND ARMS logo),
// and unmodified frames upload natively via hardware DMA without ever touching
// `0x9F00xxxx`. Only localized blocks are uploaded synchronously via
// `psx_mod_psyq_load_image`, covering both static `ANI_UploadTex` blocks and
// dynamically streamed `.ANI` cells (`~EMPTY FILE~` + 14 Save Chapter Titles).
// ---------------------------------------------------------------------------
struct HostTexBlock {
    uint8_t fl = 0;
    uint16_t vx = 0, vy = 0, vw = 0, vh = 0;
    std::vector<uint8_t> payload;
};

struct ModifiedTexBlock {
    uint8_t fl = 0;
    uint16_t vw = 0, vh = 0;
    std::vector<uint8_t> raw_en;
    std::vector<uint8_t> raw_ru;
    std::vector<uint8_t> raw_uk;
    bool has_live_target = false;
    uint16_t last_vx = 0;
    uint16_t last_vy = 0;
};

struct UiTexEntry {
    uint64_t head64_fnv;
    const char* filename;
    bool allow_live_reupload;
    std::vector<HostTexBlock> blocks_ru;
    std::vector<HostTexBlock> blocks_uk;
    uint32_t bound_orig_va = 0;
    uint32_t orig_byte_span = 0;
    std::unordered_map<uint32_t, ModifiedTexBlock> modified_by_off;
};

static UiTexEntry g_ui_tex_table[] = {
    {0x2BE7526255EC0EBBULL, "status_emb.tex",   true,  {}, {}, 0, 0, {}},
    {0xA6C50B29902D89A3ULL, "togaki.tex",       true,  {}, {}, 0, 0, {}},
    {0xD6587BE5AF32C715ULL, "btrslt_emb.tex",   true,  {}, {}, 0, 0, {}},
    {0x0B420F992AB0BD77ULL, "gameover_emb.tex", true,  {}, {}, 0, 0, {}},
    {0x702A30B0C39142F1ULL, "font.tex",         true,  {}, {}, 0, 0, {}},
    {0x602116376468149DULL, "taitoru.tex",      true,  {}, {}, 0, 0, {}},
    {0x990FB133622B538FULL, "prikura2.tex",     true,  {}, {}, 0, 0, {}},
};

struct TitlePackRec {
    uint16_t vx = 0, vy = 0, vw = 0, vh = 0;
    std::vector<uint8_t> raw;
};
static std::vector<TitlePackRec> g_title_packs[kTapcLangCount];
static uint32_t g_status_ani_va = 0;

static std::mutex g_tex_mtx;
static bool g_ui_tex_loaded = false;
static int g_last_synced_tex_lang = -1;

static bool parse_host_tex_blob(const std::vector<uint8_t>& blob, std::vector<HostTexBlock>& out) {
    out.clear();
    if (blob.size() < 16 || blob[0] != 0x0Du || blob[1] != 0x10u) return false;
    const uint16_t n_blocks = static_cast<uint16_t>(blob[2] | (blob[3] << 8));
    size_t pos = 4;
    out.reserve(n_blocks);
    for (uint16_t bi = 0; bi < n_blocks; ++bi) {
        if (pos + 12 > blob.size()) return false;
        const uint32_t hdr = static_cast<uint32_t>(blob[pos + 0]) |
                             (static_cast<uint32_t>(blob[pos + 1]) << 8) |
                             (static_cast<uint32_t>(blob[pos + 2]) << 16) |
                             (static_cast<uint32_t>(blob[pos + 3]) << 24);
        const uint32_t sz = hdr & 0x00FFFFFFu;
        const uint8_t  fl = static_cast<uint8_t>((hdr >> 24) & 0xFFu);
        if (pos + 12 + sz > blob.size()) return false;
        HostTexBlock b;
        b.fl = fl;
        b.vx = static_cast<uint16_t>(blob[pos + 4] | (blob[pos + 5] << 8));
        b.vy = static_cast<uint16_t>(blob[pos + 6] | (blob[pos + 7] << 8));
        b.vw = static_cast<uint16_t>(blob[pos + 8] | (blob[pos + 9] << 8));
        b.vh = static_cast<uint16_t>(blob[pos + 10] | (blob[pos + 11] << 8));
        b.payload.assign(blob.begin() + static_cast<ptrdiff_t>(pos + 12),
                         blob.begin() + static_cast<ptrdiff_t>(pos + 12 + sz));
        out.push_back(std::move(b));
        pos += 12u + ((sz + 3u) & ~3u);
    }
    return true;
}

static std::vector<uint8_t> decompress_tex_block_vram(uint8_t fl, uint16_t vw, uint16_t vh,
                                                      const uint8_t* payload, size_t sz) {
    const size_t total = static_cast<size_t>(vw) * static_cast<size_t>(vh) * 2u;
    std::vector<uint8_t> out(total, 0u);
    if (total == 0 || !payload || sz == 0) return out;
    const uint8_t mode = fl & 0x0Cu;
    if (mode == 4u) {
        const size_t n = std::min(total, sz);
        std::memcpy(out.data(), payload, n);
    } else if (mode == 0u) {
        // Row-major PackBits RLE (`0x8001DE1C`, `end = sz - 1`)
        size_t dst = 0;
        const size_t end = (sz > 0) ? (sz - 1u) : 0u;
        size_t i = 0;
        while (i < end && dst < total) {
            const int8_t c = static_cast<int8_t>(payload[i++]);
            if (c < 0) {
                const size_t cnt = static_cast<size_t>(-static_cast<int>(c));
                for (size_t k = 0; k < cnt && i < sz && dst < total; ++k) {
                    out[dst++] = payload[i++];
                }
            } else if (c > 0) {
                const uint8_t v = (i < sz) ? payload[i++] : 0u;
                const size_t cnt = static_cast<size_t>(c);
                for (size_t k = 0; k < cnt && dst < total; ++k) {
                    out[dst++] = v;
                }
            }
        }
    } else {
        // Column-major PackBits RLE (`0x8001DE9C`)
        const size_t stride = static_cast<size_t>(vw) * 2u;
        size_t col_next = 1;
        size_t rem_h = vh;
        size_t dst = 0;
        const size_t end = (sz > 0) ? (sz - 1u) : 0u;
        size_t i = 0;
        while (i < end && col_next <= stride) {
            const int8_t c = static_cast<int8_t>(payload[i++]);
            if (c < 0) {
                int v1 = static_cast<int>(c);
                while (true) {
                    if (dst < total && i < sz) out[dst] = payload[i];
                    if (--rem_h > 0) dst += stride;
                    else { rem_h = vh; dst = col_next++; }
                    ++v1; ++i;
                    if (v1 >= 0) break;
                }
            } else if (c > 0) {
                int v1 = static_cast<int>(c);
                const uint8_t val = (i < sz) ? payload[i] : 0u;
                while (true) {
                    if (dst < total) out[dst] = val;
                    if (--rem_h > 0) dst += stride;
                    else { rem_h = vh; dst = col_next++; }
                    if (--v1 <= 0) break;
                }
                ++i;
            }
        }
    }
    return out;
}

static void ensure_ui_tex_blobs_loaded_locked() {
    if (g_ui_tex_loaded) return;
    g_ui_tex_loaded = true;
    std::error_code ec;
    for (auto& entry : g_ui_tex_table) {
        for (int li = 0; li < 2; ++li) {
            const char* sub = (li == 0) ? "ui_tex_ru" : "ui_tex_uk";
            for (const auto& r : candidate_roots()) {
                fs::path p = r / "assets" / sub / entry.filename;
                if (!fs::is_regular_file(p, ec)) continue;
                std::ifstream fp(p, std::ios::binary);
                if (!fp) continue;
                std::vector<uint8_t> data((std::istreambuf_iterator<char>(fp)), std::istreambuf_iterator<char>());
                if (li == 0) (void)parse_host_tex_blob(data, entry.blocks_ru);
                else         (void)parse_host_tex_blob(data, entry.blocks_uk);
                break;
            }
        }
    }
    for (int lm = 0; lm < kTapcLangCount; ++lm) {
        const std::string pack_file = std::string("title_pc_pack_") + kTapcLangCodes[lm] + ".bin";
        for (const auto& r : candidate_roots()) {
            fs::path p = r / "assets" / pack_file;
            if (!fs::is_regular_file(p, ec)) continue;
            std::ifstream fp(p, std::ios::binary);
            if (!fp) continue;
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(fp)), std::istreambuf_iterator<char>());
            if (data.size() < 8 || std::memcmp(data.data(), "TAPC", 4) != 0) break;
            const uint32_t cnt = static_cast<uint32_t>(data[4]) | (static_cast<uint32_t>(data[5]) << 8) |
                                 (static_cast<uint32_t>(data[6]) << 16) | (static_cast<uint32_t>(data[7]) << 24);
            size_t pos = 8;
            g_title_packs[lm].clear();
            for (uint32_t k = 0; k < cnt && pos + 12 <= data.size(); ++k) {
                TitlePackRec rec;
                rec.vx = static_cast<uint16_t>(data[pos + 0] | (data[pos + 1] << 8));
                rec.vy = static_cast<uint16_t>(data[pos + 2] | (data[pos + 3] << 8));
                rec.vw = static_cast<uint16_t>(data[pos + 4] | (data[pos + 5] << 8));
                rec.vh = static_cast<uint16_t>(data[pos + 6] | (data[pos + 7] << 8));
                const uint32_t blen = static_cast<uint32_t>(data[pos + 8]) |
                                      (static_cast<uint32_t>(data[pos + 9]) << 8) |
                                      (static_cast<uint32_t>(data[pos + 10]) << 16) |
                                      (static_cast<uint32_t>(data[pos + 11]) << 24);
                pos += 12;
                if (pos + blen > data.size()) break;
                rec.raw.assign(data.begin() + static_cast<ptrdiff_t>(pos),
                               data.begin() + static_cast<ptrdiff_t>(pos + blen));
                pos += blen;
                g_title_packs[lm].push_back(std::move(rec));
            }
            break;
        }
    }
}

static void upload_host_vram_rect(uint16_t vx, uint16_t vy, uint16_t vw, uint16_t vh,
                                  const std::vector<uint8_t>& raw) {
    if (vw == 0 || vh == 0 || vx >= 1024u || vy >= 512u) return;
    const size_t row_bytes = static_cast<size_t>(vw) * 2u;
    if (raw.size() < row_bytes * static_cast<size_t>(vh)) return;

    // Bounce via real PS1 RAM at `0x8005B548` (1536B), preserving guest contents!
    constexpr uint32_t kBounceVa = 0x8005B548u;
    constexpr size_t kMaxBounceBytes = 1536u;
    const uint16_t max_strip_h = static_cast<uint16_t>(
        std::max<size_t>(1u, std::min<size_t>(vh, (kMaxBounceBytes - 4u) / row_bytes)));

    const size_t max_save_bytes = ((static_cast<size_t>(vw) * max_strip_h + 1u) / 2u) * 4u;
    uint8_t saved[kMaxBounceBytes];
    for (size_t i = 0; i < max_save_bytes; ++i) {
        saved[i] = psx_mod_read_byte(kBounceVa + static_cast<uint32_t>(i));
    }

    uint16_t y = 0;
    while (y < vh) {
        const uint16_t sh = std::min<uint16_t>(max_strip_h, static_cast<uint16_t>(vh - y));
        const size_t copy_bytes = row_bytes * static_cast<size_t>(sh);
        const size_t aligned_bytes = ((static_cast<size_t>(vw) * sh + 1u) / 2u) * 4u;
        const uint8_t* src = raw.data() + static_cast<size_t>(y) * row_bytes;
        for (size_t i = 0; i < copy_bytes; ++i) {
            psx_mod_write_byte(kBounceVa + static_cast<uint32_t>(i), src[i]);
        }
        for (size_t i = copy_bytes; i < aligned_bytes; ++i) {
            psx_mod_write_byte(kBounceVa + static_cast<uint32_t>(i), 0u);
        }
        (void)psx_mod_psyq_load_image(vx, static_cast<uint16_t>(vy + y), vw, sh, kBounceVa);
        y = static_cast<uint16_t>(y + sh);
    }

    for (size_t i = 0; i < max_save_bytes; ++i) {
        psx_mod_write_byte(kBounceVa + static_cast<uint32_t>(i), saved[i]);
    }
}

static bool verify_tex_still_resident(const UiTexEntry& e) {
    if (e.bound_orig_va == 0 || (e.bound_orig_va & 0x1FFFFFFFu) >= 0x00200000u) return false;
    if (psx_mod_read_byte(e.bound_orig_va) != 0x0Du || psx_mod_read_byte(e.bound_orig_va + 1u) != 0x10u) return false;
    uint8_t head64[64];
    for (uint32_t i = 0; i < 64u; ++i) head64[i] = psx_mod_read_byte(e.bound_orig_va + i);
    return fnv1a_64(head64, 64) == e.head64_fnv;
}

static void register_resident_tex_locked(uint32_t tex_va) {
    if (tex_va == 0 || (tex_va & 0x1FFFFFFFu) >= 0x00200000u) return;
    if (psx_mod_read_byte(tex_va) != 0x0Du || psx_mod_read_byte(tex_va + 1u) != 0x10u) return;

    uint8_t head64[64];
    for (uint32_t i = 0; i < 64u; ++i) head64[i] = psx_mod_read_byte(tex_va + i);
    const uint64_t h = fnv1a_64(head64, 64);

    for (auto& e : g_ui_tex_table) {
        if (e.head64_fnv != h) continue;
        if (e.bound_orig_va == tex_va && !e.modified_by_off.empty()) {
            return; // Already indexed at this exact guest VA!
        }
        e.bound_orig_va = tex_va;
        e.modified_by_off.clear();

        const uint16_t n_blocks = psx_mod_read_half(tex_va + 2u);
        const size_t max_loc = std::min(e.blocks_ru.size(), e.blocks_uk.size());
        uint32_t pos = tex_va + 4u;
        for (uint16_t bi = 0; bi < n_blocks && bi < 512u; ++bi) {
            if ((pos & 0x1FFFFFFFu) + 12u >= 0x00200000u) break;
            const uint32_t hdr = psx_mod_read_word(pos);
            const uint32_t sz  = hdr & 0x00FFFFFFu;
            const uint8_t  fl  = static_cast<uint8_t>((hdr >> 24) & 0xFFu);
            const uint16_t vw  = psx_mod_read_half(pos + 8u);
            const uint16_t vh  = psx_mod_read_half(pos + 10u);
            if ((pos & 0x1FFFFFFFu) + 12u + sz > 0x00200000u) break;

            if (bi < max_loc) {
                const auto& bru = e.blocks_ru[bi];
                const auto& buk = e.blocks_uk[bi];
                bool differs = (bru.fl != fl || buk.fl != fl ||
                                bru.payload.size() != sz || buk.payload.size() != sz);
                std::vector<uint8_t> orig_payload;
                if (!differs) {
                    orig_payload.resize(sz);
                    for (uint32_t k = 0; k < sz; ++k) {
                        orig_payload[k] = psx_mod_read_byte(pos + 12u + k);
                        if (orig_payload[k] != bru.payload[k] || orig_payload[k] != buk.payload[k]) {
                            differs = true;
                        }
                    }
                } else {
                    orig_payload.resize(sz);
                    for (uint32_t k = 0; k < sz; ++k) {
                        orig_payload[k] = psx_mod_read_byte(pos + 12u + k);
                    }
                }
                if (differs && vw > 0 && vh > 0) {
                    ModifiedTexBlock mb;
                    mb.fl = fl;
                    mb.vw = vw;
                    mb.vh = vh;
                    mb.raw_en = decompress_tex_block_vram(fl, vw, vh, orig_payload.data(), orig_payload.size());
                    mb.raw_ru = decompress_tex_block_vram(bru.fl, bru.vw, bru.vh, bru.payload.data(), bru.payload.size());
                    mb.raw_uk = decompress_tex_block_vram(buk.fl, buk.vw, buk.vh, buk.payload.data(), buk.payload.size());
                    e.modified_by_off.emplace(pos - tex_va, std::move(mb));
                }
            }
            pos += 12u + ((sz + 3u) & ~3u);
        }
        e.orig_byte_span = pos - tex_va;
        return;
    }
}

static void upload_title_pc_pack_locked(int lang_mode) {
    const int idx = (lang_mode >= 0 && lang_mode < kTapcLangCount) ? lang_mode : 0;
    const auto& vec = g_title_packs[idx].empty() ? g_title_packs[0] : g_title_packs[idx];
    for (const auto& rec : vec) {
        upload_host_vram_rect(rec.vx, rec.vy, rec.vw, rec.vh, rec.raw);
    }
}

static void sync_status_ani_empty_file_y(int lang_mode) {
    if (g_status_ani_va == 0 || (g_status_ani_va & 0x1FFFFFFFu) >= 0x00200000u) return;
    const uint32_t hdr = psx_mod_read_word(g_status_ani_va);
    if ((hdr & 0xFFu) != 0x0Eu || (hdr & 0x40000000u) == 0u) return;
    if (psx_mod_read_half(g_status_ani_va + 8u) != 622u) return;
    const uint32_t o2_va = psx_mod_read_word(g_status_ani_va + 24u);
    if ((o2_va & 0x1FFFFFFFu) >= 0x001FA000u) return;
    const int16_t target_fy = (lang_mode == 1 || lang_mode == 2) ? 12 : 16;
    for (uint32_t spr_idx : {240u, 523u}) {
        const uint32_t fy_va = o2_va + spr_idx * 12u + 6u;
        const int16_t fx = static_cast<int16_t>(psx_mod_read_half(fy_va - 2u));
        if (fx == 94) {
            psx_mod_write_half(fy_va, static_cast<uint16_t>(target_fy));
        }
    }
}

static void sync_live_uploaded_tex_if_lang_changed(CPUState* /*cpu*/) {
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    const int lang_mode = tapc_lang_code_to_id(lang_buf);
    if (lang_mode == g_last_synced_tex_lang) return;

    std::lock_guard<std::mutex> lk(g_tex_mtx);
    ensure_ui_tex_blobs_loaded_locked();
    g_last_synced_tex_lang = lang_mode;
    sync_status_ani_empty_file_y(lang_mode);

    for (const auto& e : g_ui_tex_table) {
        if (!e.allow_live_reupload || !verify_tex_still_resident(e)) continue;
        const bool is_title_sheet = (std::strcmp(e.filename, "taitoru.tex") == 0);
        const bool is_togaki_sheet = (std::strcmp(e.filename, "togaki.tex") == 0);
        if (is_title_sheet) {
            upload_title_pc_pack_locked(lang_mode);
        }
        for (const auto& kv : e.modified_by_off) {
            const auto& mb = kv.second;
            if (!mb.has_live_target) continue;
            if ((mb.fl & 0x08u) != 0u && !is_title_sheet && !is_togaki_sheet) continue;
            const auto& raw = (lang_mode == 1) ? mb.raw_ru :
                              (lang_mode == 2) ? mb.raw_uk : mb.raw_en;
            upload_host_vram_rect(mb.last_vx, mb.last_vy, mb.vw, mb.vh, raw);
        }
    }
}

static int override_ani_upload_tex(CPUState* cpu) {
    const uint32_t tex_va = cpu->gpr[4];
    int lang_mode = 0;
    bool is_taitoru = false;
    bool is_gameover = false;
    {
        std::lock_guard<std::mutex> lk(g_tex_mtx);
        ensure_ui_tex_blobs_loaded_locked();
        register_resident_tex_locked(tex_va);
        char lang_buf[32] = {};
        text_xlate_get_language(lang_buf, sizeof(lang_buf));
        lang_mode = tapc_lang_code_to_id(lang_buf);
        g_last_synced_tex_lang = lang_mode;
        for (const auto& e : g_ui_tex_table) {
            if (e.bound_orig_va == tex_va) {
                if (std::strcmp(e.filename, "taitoru.tex") == 0) is_taitoru = true;
                else if (std::strcmp(e.filename, "gameover_emb.tex") == 0) is_gameover = true;
            }
        }
    }
    func_override_call_original(cpu);
    if (is_taitoru) {
        std::lock_guard<std::mutex> lk(g_tex_mtx);
        upload_title_pc_pack_locked(lang_mode);
    }
    if (is_gameover) {
        tapc::hd_banner_trigger(tapc::HdBannerKind::GameOver, nullptr, 5500);
    }
    return 1;
}

static int override_ani_bind(CPUState* cpu) {
    const uint32_t ani_va = cpu->gpr[5]; // a1 = ani_ptr in `0x8001B960` (`ANI_Bind`)
    const uint32_t tex_va = cpu->gpr[6]; // a2 = tex_ptr in `0x8001B960` (`ANI_Bind`)
    int lang_mode = 0;
    {
        std::lock_guard<std::mutex> lk(g_tex_mtx);
        ensure_ui_tex_blobs_loaded_locked();
        register_resident_tex_locked(tex_va);
        char lang_buf[32] = {};
        text_xlate_get_language(lang_buf, sizeof(lang_buf));
        lang_mode = tapc_lang_code_to_id(lang_buf);
    }
    func_override_call_original(cpu);
    if (ani_va != 0 && (ani_va & 0x1FFFFFFFu) < 0x00200000u &&
        (psx_mod_read_word(ani_va) & 0xFFu) == 0x0Eu &&
        psx_mod_read_half(ani_va + 8u) == 622u) {
        std::lock_guard<std::mutex> lk(g_tex_mtx);
        g_status_ani_va = ani_va;
        sync_status_ani_empty_file_y(lang_mode);
    }
    return 1;
}

static int override_ani_load_cell_block(CPUState* cpu) {
    // Handles BOTH `0x8001CF8C` (static block upload inside ANI_UploadTex) AND
    // `0x8001D13C` (dynamic `.ANI` cell streaming, including `#320` `~EMPTY FILE~`!).
    const uint32_t block_va = cpu->gpr[4];
    if ((block_va & 0x1FFFFFFFu) >= 0x00200000u || block_va == 0) {
        return 0;
    }
    const uint16_t target_vx = static_cast<uint16_t>(cpu->gpr[5] & 0xFFFFu);
    const uint16_t target_vy = static_cast<uint16_t>(cpu->gpr[6] & 0xFFFFu);

    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    const int lang_mode = tapc_lang_code_to_id(lang_buf);

    std::lock_guard<std::mutex> lk(g_tex_mtx);
    ensure_ui_tex_blobs_loaded_locked();

    for (auto& e : g_ui_tex_table) {
        if (e.bound_orig_va == 0 || e.orig_byte_span == 0) continue;
        if (block_va < e.bound_orig_va + 4u || block_va >= e.bound_orig_va + e.orig_byte_span) continue;
        if (!verify_tex_still_resident(e)) continue;

        auto it = e.modified_by_off.find(block_va - e.bound_orig_va);
        if (it == e.modified_by_off.end()) {
            return 0; // Unmodified block (8bpp art, CLUTs, borders) -> native upload!
        }

        auto& mb = it->second;
        mb.has_live_target = true;
        mb.last_vx = target_vx;
        mb.last_vy = target_vy;

        if (lang_mode != 1 && lang_mode != 2) {
            return 0;
        }

        upload_host_vram_rect(target_vx, target_vy, mb.vw, mb.vh,
                              (lang_mode == 1) ? mb.raw_ru : mb.raw_uk);
        g_tex_swap_hits.fetch_add(1, std::memory_order_relaxed);
        cpu->gpr[2] = 0;
        psx_advance_cycles(80u);
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Override 11: `0x8008B32C` (`MAP.BIN` UnlockPlayerControl) & FMV PGXP Guard
// ---------------------------------------------------------------------------
static int override_map_unlock_player(CPUState* cpu) {
    // Verify MAP.BIN `UnlockPlayerControl` body (`jal 0x800237F0` & `sw zero, 908(a0)`)
    if (psx_mod_read_word(0x8008B334u) != 0x0C008DFCu ||
        psx_mod_read_word(0x8008B360u) != 0xAC80038Cu) {
        return 0;
    }
    const uint32_t caller_ra = cpu->gpr[31];
    func_override_call_original(cpu);

    // Belt-and-suspenders safeguard: if a player ever fast-skips Kant Village `id=10`
    // with Triangle before frame 187, clear residual forced animation `75` (`0x004B`)
    // when MAP.BIN unlocks free walking control (`walk_mode == 0`).
    if (psx_mod_read_word(0x8009A310u) == 0u &&
        static_cast<int16_t>(psx_mod_read_half(0x8009A31Cu)) == 75) {
        (void)psx_mod_call_guest(cpu, 0x80078438u, caller_ra, 0xFFFFFFFFu, 16u, 0u, 0u);
    }
    return 1;
}

static bool g_fmv_pgxp_suspended = false;
static int  g_saved_pgxp_enabled = 0;
static int  g_saved_pgxp_cpu_mode = 0;
static uint64_t g_vblank_tick_count = 0;
static uint64_t g_sprt_atlas_last_vblank = 0;
static uint8_t  g_sprt_adv[256] = {};
static std::vector<uint8_t> g_sprt_strip_upper_lower; // 256x20 4bpp (v=30..49)
static std::vector<uint8_t> g_sprt_strip_ext;         // 256x10 4bpp (v=60..69)
static bool g_sprt_strips_built = false;

static void build_sprt_cyrillic_strips_once() {
    if (g_sprt_strips_built) return;
    g_sprt_strips_built = true;
    ensure_guest_arenas_initialized();
    // In TPage 0x001E (CLUT 0x7F38): nibble 0 = opaque white (0xFFFF), nibble 1 = transparent (0x0000)!
    g_sprt_strip_upper_lower.assign(64u * 20u * 2u, 0x11u);
    g_sprt_strip_ext.assign(64u * 10u * 2u, 0x11u);

    auto put_px = [](std::vector<uint8_t>& buf, int x, int y) {
        if (x < 0 || x >= 256 || y < 0) return;
        const size_t off = static_cast<size_t>(y) * 128u + static_cast<size_t>(x >> 1);
        if (off >= buf.size()) return;
        if ((x & 1) == 0) buf[off] = static_cast<uint8_t>((buf[off] & 0xF0u) | 0x00u);
        else              buf[off] = static_cast<uint8_t>((buf[off] & 0x0Fu) | 0x00u);
    };

    auto blit_from_cyr = [&](uint8_t code, std::vector<uint8_t>& buf, int u0, int v0, bool is_upper) {
        const auto& hc = g_cyr_cells[code];
        if (!hc.defined) return;
        const bool has_top_accent = (code == 0xC9u || code == GLYPH_RU_YO_CAP || code == GLYPH_UKR_YI_CAP);
        int row_map[8];
        if (is_upper) {
            if (has_top_accent) {
                const int m[8] = {0, 1, 2, 4, 5, 8, 9, 10};
                std::memcpy(row_map, m, sizeof(row_map));
            } else {
                const int m[8] = {1, 2, 4, 5, 6, 8, 9, 10};
                std::memcpy(row_map, m, sizeof(row_map));
            }
        } else if (code == 0xE5u || code == GLYPH_UKR_YE_SML || code == GLYPH_RU_YO_SML) {
            // Keep `src[7]` ("#....") instead of `src[8]` ("#..#.") so lowercase `е`/`є`/`ё`
            // stay cleanly open on the right and never look like `ө` (0 with a bar)!
            const int m[8] = {1, 2, 4, 5, 6, 7, 9, 10};
            std::memcpy(row_map, m, sizeof(row_map));
        } else {
            const int m[8] = {1, 2, 4, 5, 6, 8, 9, 10};
            std::memcpy(row_map, m, sizeof(row_map));
        }
        for (int dy = 0; dy < 8; ++dy) {
            const int sy = row_map[dy];
            for (int gx = 0; gx < hc.ink_w && gx < 6; ++gx) {
                if (hc.px[sy][hc.x_min + gx] != 0) {
                    put_px(buf, u0 + 1 + gx, v0 + dy);
                }
            }
        }
        g_sprt_adv[code] = static_cast<uint8_t>(std::clamp<int>(hc.ink_w + 1, 3, 6));
    };

    for (uint32_t c = 0xC0u; c <= 0xDFu; ++c) {
        blit_from_cyr(static_cast<uint8_t>(c), g_sprt_strip_upper_lower, static_cast<int>((c - 0xC0u) * 8u), 0, true);
    }
    for (uint32_t c = 0xE0u; c <= 0xFFu; ++c) {
        blit_from_cyr(static_cast<uint8_t>(c), g_sprt_strip_upper_lower, static_cast<int>((c - 0xE0u) * 8u), 10, false);
    }
    for (uint32_t c = 0x88u; c <= 0x96u; ++c) {
        const bool up = (c == GLYPH_UKR_I_CAP || c == GLYPH_UKR_G_CAP || c == GLYPH_UKR_YE_CAP ||
                         c == GLYPH_UKR_YI_CAP || c == GLYPH_RU_YO_CAP || c == GLYPH_NUMERO);
        blit_from_cyr(static_cast<uint8_t>(c), g_sprt_strip_ext, static_cast<int>((c - 0x88u) * 8u), 0, up);
    }
    // Extra ASCII punctuation on v=60 slots 15..21 (',', '\'', ':', '!', '(', ')', '%')
    struct ExtraPunc { uint8_t ch; int slot; uint8_t adv; const char* rows[8]; };
    static const ExtraPunc kExtra[] = {
        {'\'', 15, 3, {".#.",".#.","...","...","...","...","...","..."}},
        {',',  16, 3, {"...","...","...","...","...",".#.",".#.","#.."}},
        {':',  17, 3, {"...","...",".#.","...","...",".#.","...","..."}},
        {'!',  18, 3, {".#.",".#.",".#.",".#.",".#.","...",".#.","..."}},
        {'(',  19, 4, {"..#",".#.","#..","#..","#..",".#.","..#","..."}},
        {')',  20, 4, {"#..",".#.","..#","..#","..#",".#.","#..","..."}},
        {'%',  21, 6, {"#..#.","...#.","..#..",".#...","#..#.", ".....",".....","....."}},
    };
    for (const auto& ep : kExtra) {
        g_sprt_adv[ep.ch] = ep.adv;
        for (int dy = 0; dy < 8; ++dy) {
            const char* r = ep.rows[dy];
            for (int dx = 0; r[dx]; ++dx) {
                if (r[dx] == '#') put_px(g_sprt_strip_ext, ep.slot * 8 + 1 + dx, dy);
            }
        }
    }
}

static bool map_sprt_char_uv(uint8_t c, uint8_t& u, uint8_t& v, int& adv) {
    if (c >= '0' && c <= '9') { u = static_cast<uint8_t>((c - '0') * 8 + 120); v = 0;  adv = 6; return true; }
    if (c >= 'A' && c <= 'Z') { u = static_cast<uint8_t>((c - 'A') * 8);       v = 10; adv = 6; return true; }
    if (c >= 'a' && c <= 'z') { u = static_cast<uint8_t>((c - 'a' + 1) * 8);   v = 20; adv = (c == 'i' || c == 'l') ? 5 : 6; return true; }
    if (c == '+') { u = 16;  v = 0;  adv = 6; return true; }
    if (c == '-') { u = 120; v = 50; adv = 6; return true; }
    if (c == '.') { u = 24;  v = 0;  adv = 4; return true; }
    if (c == '/') { u = 112; v = 50; adv = 6; return true; }
    if (c == '=') { u = 96;  v = 50; adv = 6; return true; }
    if (c == '?') { u = 0;   v = 0;  adv = 6; return true; }
    if (c >= 0xC0u && c <= 0xDFu) { u = static_cast<uint8_t>((c - 0xC0u) * 8u); v = 30; adv = g_sprt_adv[c] ? g_sprt_adv[c] : 5; return true; }
    if (c >= 0xE0u && c <= 0xFFu) { u = static_cast<uint8_t>((c - 0xE0u) * 8u); v = 40; adv = g_sprt_adv[c] ? g_sprt_adv[c] : 5; return true; }
    if (c >= 0x88u && c <= 0x96u) { u = static_cast<uint8_t>((c - 0x88u) * 8u); v = 60; adv = g_sprt_adv[c] ? g_sprt_adv[c] : 5; return true; }
    switch (c) {
        case '\'': u = 15 * 8; v = 60; adv = 3; return true;
        case ',':  u = 16 * 8; v = 60; adv = 3; return true;
        case ':':  u = 17 * 8; v = 60; adv = 3; return true;
        case '!':  u = 18 * 8; v = 60; adv = 3; return true;
        case '(':  u = 19 * 8; v = 60; adv = 4; return true;
        case ')':  u = 20 * 8; v = 60; adv = 4; return true;
        case '%':  u = 21 * 8; v = 60; adv = 6; return true;
        default: return false;
    }
}

// ---------------------------------------------------------------------------
// Override 12: `0x8002C0A8` (`SPRT` 8x10 UI String Renderer — Weapons, Elements, Items!)
// ---------------------------------------------------------------------------
static int override_sprt_draw_string(CPUState* cpu) {
    char lang_buf[32] = {};
    text_xlate_get_language(lang_buf, sizeof(lang_buf));
    if (!tapc_is_localized_lang(lang_buf)) {
        return 0;
    }

    const uint32_t str_va = cpu->gpr[4];
    if (str_va == 0) {
        return 0;
    }

    char raw_buf[160];
    size_t len = 0;
    if (!read_guest_printable_string(str_va, raw_buf, sizeof(raw_buf), len) || len == 0) {
        return 0;
    }

    const std::string tr = lookup_guest_translation(raw_buf, len, lang_buf, true);
    if (tr.empty()) {
        // Pure numeric / untranslated ASCII -> let original 0x8002C0A8 handle it natively!
        bool has_non_ascii = false;
        for (size_t i = 0; i < len; ++i) {
            if (static_cast<uint8_t>(raw_buf[i]) >= 0x80u) { has_non_ascii = true; break; }
        }
        if (!has_non_ascii) return 0;
    }

    build_sprt_cyrillic_strips_once();
    if (g_sprt_atlas_last_vblank != g_vblank_tick_count || g_sprt_atlas_last_vblank == 0) {
        g_sprt_atlas_last_vblank = g_vblank_tick_count ? g_vblank_tick_count : 1u;
        upload_host_vram_rect(896u, 286u, 64u, 20u, g_sprt_strip_upper_lower);
        upload_host_vram_rect(896u, 316u, 64u, 10u, g_sprt_strip_ext);
    }

    const std::string gb = tr.empty() ? std::string(raw_buf, len) : utf8_to_game_bytes(tr);
    const uint32_t caller_ra = cpu->gpr[31];
    int16_t cur_x = static_cast<int16_t>(cpu->gpr[5] & 0xFFFFu);
    const int16_t y0 = static_cast<int16_t>(cpu->gpr[6] & 0xFFFFu);
    uint8_t max_chars = psx_mod_read_byte(cpu->gpr[29] + 16u);
    if (max_chars == 0) max_chars = 100u;

    // Compute total pixel width for right-aligned Status Screen Weapon (0x801DDA48) & Element (0x801DDA90)
    int total_px = 0;
    for (size_t i = 0; i < gb.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(gb[i]);
        if (c == ' ') { total_px += 3; continue; }
        uint8_t u = 0, v = 0;
        int adv = 0;
        if (map_sprt_char_uv(c, u, v, adv)) total_px += adv;
    }
    if (total_px > 0) total_px -= 1;

    if (caller_ra == 0x801DDA48u || caller_ra == 0x801DDA90u) {
        cur_x = static_cast<int16_t>(146 - total_px);
    }

    const int max_px_limit = (max_chars < 24u && caller_ra != 0x801DDA48u && caller_ra != 0x801DDA90u)
                                 ? static_cast<int>(max_chars) * 6 + 4
                                 : 240;

    const uint8_t r0 = psx_mod_read_byte(0x80068E78u);
    const uint8_t g0 = psx_mod_read_byte(0x80068E79u);
    const uint8_t b0 = psx_mod_read_byte(0x80068E7Au);
    const uint8_t abr = psx_mod_read_byte(0x80068E7Bu);
    const bool semi_trans = (abr != 0xFFu);

    int drawn_px = 0;
    for (size_t i = 0; i < gb.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(gb[i]);
        if (c == ' ') {
            cur_x = static_cast<int16_t>(cur_x + 3);
            drawn_px += 3;
            continue;
        }
        uint8_t u = 0, v = 0;
        int adv = 0;
        if (!map_sprt_char_uv(c, u, v, adv)) continue;
        if (drawn_px + adv > max_px_limit) break;

        const uint32_t prim = psx_mod_call_guest(cpu, 0x800184DCu, caller_ra, 0u, 20u, 0u, 0u);
        if (prim != 0 && (prim & 0x1FFFFFFFu) < 0x00200000u) {
            psx_mod_write_byte(prim + 3u, 4u);
            psx_mod_write_byte(prim + 4u, r0);
            psx_mod_write_byte(prim + 5u, g0);
            psx_mod_write_byte(prim + 6u, b0);
            psx_mod_write_byte(prim + 7u, semi_trans ? 0x66u : 0x64u);
            psx_mod_write_half(prim + 8u, static_cast<uint16_t>(cur_x));
            psx_mod_write_half(prim + 10u, static_cast<uint16_t>(y0));
            psx_mod_write_byte(prim + 12u, u);
            psx_mod_write_byte(prim + 13u, v);
            psx_mod_write_half(prim + 14u, 0x7F38u);
            psx_mod_write_half(prim + 16u, 8u);
            psx_mod_write_half(prim + 18u, 10u);
        }
        cur_x = static_cast<int16_t>(cur_x + adv);
        drawn_px += adv;
    }

    const uint32_t tpage_prim = psx_mod_call_guest(cpu, 0x800184DCu, caller_ra, 0u, 8u, 0u, 0u);
    if (tpage_prim != 0 && (tpage_prim & 0x1FFFFFFFu) < 0x00200000u) {
        const uint32_t tp = 0x001Eu | (semi_trans ? (static_cast<uint32_t>(abr & 3u) << 5) : 0u);
        (void)psx_mod_call_guest(cpu, 0x80036E48u, caller_ra, tpage_prim, 0u, 0u, tp);
    }

    g_string_sub_hits.fetch_add(1, std::memory_order_relaxed);
    psx_advance_cycles(60u);
    return 1;
}

static void tapc_session_reset() {
    g_fmv_pgxp_suspended = false;
    g_saved_pgxp_enabled = 0;
    g_saved_pgxp_cpu_mode = 0;
    g_last_synced_tex_lang = -1;
    g_status_ani_va = 0;
    g_sprt_atlas_last_vblank = 0;
    tapc_trophies_cheats_reset();
    tapc::hd_title_session_reset();
    tapc_qol_reset();
    g_tapc_mc_checking_frames.store(0, std::memory_order_relaxed);
#ifdef __ANDROID__
    ensure_guest_arenas_initialized();
#endif
}

static void tapc_vblank_tick() {
    ++g_vblank_tick_count;
    tapc_trophies_cheats_tick();
    tapc_qol_tick();
    tapc::hd_title_vblank_tick();
    {
        static uint16_t s_prev_pad = 0;
        const uint16_t cur_pad = psx_mod_read_half(0x8005F680u);
        const uint16_t edge = static_cast<uint16_t>(cur_pad & ~s_prev_pad);
        s_prev_pad = cur_pad;
        if (edge != 0) tapc::hd_memcard_on_pad_pressed(edge);
    }
    // During 24-bit `.STR` FMV movies (`gpu_display_is_depth24() != 0`), there is zero
    // 3D GTE geometry; temporarily suspending PGXP eliminates any CPU-propagation overhead
    // so CD-XA / SPU movie audio stays 100% stutter-free regardless of Launcher toggles!
    const bool in_fmv = (gpu_display_is_depth24() != 0);
    if (in_fmv) {
        tapc::hd_memcard_set_active(false);
        if (!g_fmv_pgxp_suspended) {
            g_saved_pgxp_enabled  = pgxp_enabled();
            g_saved_pgxp_cpu_mode = pgxp_cpu_mode();
            if (g_saved_pgxp_enabled || g_saved_pgxp_cpu_mode) {
                pgxp_set_cpu_mode(0);
                pgxp_set_enabled(0);
                g_fmv_pgxp_suspended = true;
            }
        }
    } else if (g_fmv_pgxp_suspended) {
        pgxp_set_enabled(g_saved_pgxp_enabled);
        pgxp_set_cpu_mode(g_saved_pgxp_cpu_mode);
        g_fmv_pgxp_suspended = false;
    }
}

static int override_draw_sync(CPUState* /*cpu*/) {
    tapc_vblank_tick();
    return 0;
}

// ---------------------------------------------------------------------------
// Overrides 10 & 11: Native "EXIT GAME" / "ВЫХОД ИЗ ИГРЫ" / "ВИХІД З ГРИ" Row
// on Thousand Arms' Title Screen (`0x80024CD0`)
// ---------------------------------------------------------------------------
static std::atomic<int> g_title_last_cursor{-1};
static std::atomic<int> g_title_exit_countdown{0};
static std::atomic<uint64_t> g_title_draw_frames{0};
static int g_title_menu_row = 0; // 0 = START, 1 = CONTINUE, 2 = EXIT GAME
static int32_t g_prev_title_state = -1;

static int override_title_pad_read(CPUState* cpu) {
    tapc_vblank_tick();
    const uint32_t caller_ra = cpu->gpr[31];
    if (caller_ra != 0x80025004u) {
        return 0;
    }

    func_override_call_original(cpu);

    if (g_title_exit_countdown.load(std::memory_order_relaxed) > 0) {
        const int rem = g_title_exit_countdown.fetch_sub(1, std::memory_order_relaxed) - 1;
        if (rem <= 0) {
            std::fflush(stdout);
            std::exit(0);
        }
        return 1;
    }

    const int32_t title_state = static_cast<int32_t>(psx_mod_read_word(0x8005BE30u));
    const int32_t fade_busy   = static_cast<int32_t>(cpu->gpr[19]);
    if (title_state != 1) {
        if (g_prev_title_state != title_state && title_state == 0) {
            g_title_menu_row = 0;
        }
        g_prev_title_state = title_state;
        return 1;
    }
    if (g_prev_title_state != 1) {
        g_title_menu_row = static_cast<int>(static_cast<int16_t>(cpu->gpr[23] & 0xFFFFu));
        if (g_title_menu_row < 0 || g_title_menu_row > 2) g_title_menu_row = 0;
        g_prev_title_state = 1;
    }
    if (fade_busy != 0) {
        return 1;
    }

    const uint16_t pressed = psx_mod_read_half(0x8005F680u);
    if (pressed & 0x0010u) { // D-Pad Up
        psx_mod_write_half(0x8005F680u, static_cast<uint16_t>(pressed & ~0x0010u));
        if (g_title_menu_row > 0) {
            g_title_menu_row -= 1;
            (void)psx_mod_call_guest(cpu, 0x800273DCu, caller_ra, 0u, 1u, 0u, 0u);
        }
    } else if (pressed & 0x0040u) { // D-Pad Down
        psx_mod_write_half(0x8005F680u, static_cast<uint16_t>(pressed & ~0x0040u));
        if (g_title_menu_row < 2) {
            g_title_menu_row += 1;
            (void)psx_mod_call_guest(cpu, 0x800273DCu, caller_ra, 0u, 1u, 0u, 0u);
        }
    } else if ((pressed & 0x4008u) && g_title_menu_row == 2) { // Cross or Start on EXIT GAME!
        psx_mod_write_half(0x8005F680u, static_cast<uint16_t>(pressed & ~0x4008u));
        (void)psx_mod_call_guest(cpu, 0x800273DCu, caller_ra, 0u, 3u, 0u, 0u);
        SDL_Event quit_ev{};
        quit_ev.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit_ev);
        g_title_exit_countdown.store(4, std::memory_order_relaxed);
    }

    cpu->gpr[23] = (g_title_menu_row == 1) ? 1u : 0u;
    g_title_last_cursor.store(g_title_menu_row, std::memory_order_relaxed);
    return 1;
}

// Push a hardware-CLUT-modulated `POLY_FT4` onto Title Screen OT bucket 10 (TPage `tx=11, ty=1`: `vx=704, vy=256`)
static void push_title_poly_ft4(CPUState* cpu, uint32_t site_ra,
                                int16_t x, int16_t y, uint16_t w, uint16_t h,
                                uint8_t u, uint8_t v, uint16_t clut_id, uint16_t tpage_id) {
    const uint32_t prim_va = psx_mod_call_guest(cpu, 0x800184DCu, site_ra, 10u, 40u, 0u, 0u);
    if (prim_va == 0 || (prim_va & 0x1FFFFFFFu) >= 0x00200000u) return;

    psx_mod_write_byte(prim_va + 3u, 9u);
    psx_mod_write_byte(prim_va + 4u, 0x80u);
    psx_mod_write_byte(prim_va + 5u, 0x80u);
    psx_mod_write_byte(prim_va + 6u, 0x80u);
    psx_mod_write_byte(prim_va + 7u, 0x2Cu);

    psx_mod_write_half(prim_va + 8u,  static_cast<uint16_t>(x));
    psx_mod_write_half(prim_va + 10u, static_cast<uint16_t>(y));
    psx_mod_write_byte(prim_va + 12u, u);
    psx_mod_write_byte(prim_va + 13u, v);
    psx_mod_write_half(prim_va + 14u, clut_id);

    psx_mod_write_half(prim_va + 16u, static_cast<uint16_t>(x + static_cast<int16_t>(w)));
    psx_mod_write_half(prim_va + 18u, static_cast<uint16_t>(y));
    psx_mod_write_byte(prim_va + 20u, static_cast<uint8_t>(u + w));
    psx_mod_write_byte(prim_va + 21u, v);
    psx_mod_write_half(prim_va + 22u, tpage_id);

    psx_mod_write_half(prim_va + 24u, static_cast<uint16_t>(x));
    psx_mod_write_half(prim_va + 26u, static_cast<uint16_t>(y + static_cast<int16_t>(h)));
    psx_mod_write_byte(prim_va + 28u, u);
    psx_mod_write_byte(prim_va + 29u, static_cast<uint8_t>(v + h));
    psx_mod_write_half(prim_va + 30u, 0u);

    psx_mod_write_half(prim_va + 32u, static_cast<uint16_t>(x + static_cast<int16_t>(w)));
    psx_mod_write_half(prim_va + 34u, static_cast<uint16_t>(y + static_cast<int16_t>(h)));
    psx_mod_write_byte(prim_va + 36u, static_cast<uint8_t>(u + w));
    psx_mod_write_byte(prim_va + 37u, static_cast<uint8_t>(v + h));
    psx_mod_write_half(prim_va + 38u, 0u);
}

static bool g_in_title_draw_reentry = false;

static int override_title_draw_anim(CPUState* cpu) {
    if (g_in_title_draw_reentry) return 0;
    const uint32_t caller_ra = cpu->gpr[31];
    // Cover ALL TitleMain draw sites (`state 0` PRESS START `0x80025140..` + `state 1` MENU + `state 2` FADE)
    if (caller_ra < 0x80025140u || caller_ra > 0x80025304u) {
        return 0;
    }
    sync_live_uploaded_tex_if_lang_changed(cpu);

    constexpr uint16_t kTPage4Bpp   = 0x001Bu; // tx=11 (vx=704), ty=1 (vy=256), 4bpp
    constexpr uint16_t kTPage8Bpp   = 0x009Bu; // tx=11 (vx=704), ty=1 (vy=256), 8bpp
    constexpr uint16_t kClutLogo256 = static_cast<uint16_t>((252u << 6) | (320u >> 4)); // CLUT #34
    constexpr uint16_t kClutBlack16 = static_cast<uint16_t>((250u << 6) | (320u >> 4)); // CLUT #13
    constexpr uint16_t kClutGrey16  = static_cast<uint16_t>((249u << 6) | (352u >> 4)); // CLUT #32

    const uint32_t anim_id = cpu->gpr[4];
    const int16_t  dy_arg  = static_cast<int16_t>(cpu->gpr[7] & 0xFFFFu);

    // 1. Animated `Thousand Arms PC` + `by Santolege (2026\2027)`:
    //    Moves in lockstep with `dy_arg` (`s3 = 48 -> 0` slide-up) and hardware CLUT fade (`s5 = 0..32`)!
    if (anim_id == 1u) {
        char lbuf[32] = {};
        text_xlate_get_language(lbuf, sizeof(lbuf));
        const int32_t title_state = static_cast<int32_t>(psx_mod_read_word(0x8005BE30u));
        const int32_t fade_s5 = static_cast<int32_t>(cpu->gpr[21]);
        tapc::hd_title_begin_frame(title_state, dy_arg, fade_s5, lbuf);

        g_in_title_draw_reentry = true;
        const uint32_t save_a0 = cpu->gpr[4], save_a1 = cpu->gpr[5];
        const uint32_t save_a2 = cpu->gpr[6];

        // Added to OT[10] BEFORE original Anim 1 -> rendered ON TOP of Anim 1's bottom border!
        push_title_poly_ft4(cpu, caller_ra, -88, static_cast<int16_t>(13 + dy_arg),
                            176u, 14u, 0u, 42u, kClutBlack16, kTPage4Bpp);
        push_title_poly_ft4(cpu, caller_ra, -41, static_cast<int16_t>(-28 + dy_arg),
                            84u, 40u, 0u, 0u, kClutLogo256, kTPage8Bpp);

        cpu->gpr[4] = save_a0;
        cpu->gpr[5] = save_a1;
        cpu->gpr[6] = save_a2;
        cpu->gpr[7] = static_cast<uint32_t>(static_cast<int32_t>(dy_arg) - 20);
        func_override_call_original(cpu);
        g_in_title_draw_reentry = false;
        return 1;
    }

    // 2. Unified `Georgia Bold` `PRESS START BUTTON` (`Anim 3` in state 0)
    if (anim_id == 3u) {
        tapc::hd_title_mark_press_start();
        g_in_title_draw_reentry = true;
        push_title_poly_ft4(cpu, caller_ra, -120, 36, 240u, 16u, 0u, 58u, kClutBlack16, kTPage4Bpp);
        g_in_title_draw_reentry = false;
        psx_advance_cycles(40u);
        return 1;
    }

    // 3. Unified `Georgia Bold` 3-row menu (`START` / `CONTINUE` / `EXIT GAME`) in EN, RU, and UK!
    if (anim_id == 4u || anim_id == 5u) {
        if (caller_ra == 0x80025268u) {
            tapc::hd_title_mark_menu(g_title_menu_row);
            g_in_title_draw_reentry = true;
            const bool sel0 = (g_title_menu_row == 0);
            const bool sel1 = (g_title_menu_row == 1);
            const bool sel2 = (g_title_menu_row == 2);
            push_title_poly_ft4(cpu, caller_ra, -88, 58, 176u, 16u, 0u,
                                sel2 ? 140u : 156u, sel2 ? kClutBlack16 : kClutGrey16, kTPage4Bpp);
            push_title_poly_ft4(cpu, caller_ra, -88, 43, 176u, 16u, 0u,
                                sel1 ? 108u : 124u, sel1 ? kClutBlack16 : kClutGrey16, kTPage4Bpp);
            push_title_poly_ft4(cpu, caller_ra, -88, 28, 176u, 16u, 0u,
                                sel0 ? 76u : 92u,   sel0 ? kClutBlack16 : kClutGrey16, kTPage4Bpp);
            g_title_draw_frames.fetch_add(1, std::memory_order_relaxed);
            g_in_title_draw_reentry = false;
        }
        psx_advance_cycles(40u);
        return 1;
    }

    // 4. Copyright block (`Anim 2`) shifted cleanly down below `EXIT GAME`
    if (anim_id == 2u) {
        tapc::hd_title_mark_copyright();
        cpu->gpr[7] = 16u;
        func_override_call_original(cpu);
        return 1;
    }

    if (anim_id == 6u) {
        func_override_call_original(cpu);
        return 1;
    }

    return 0;
}

// ---------------------------------------------------------------------------
// Live Text Export Action (invoked from F10 In-Game Menu -> System)
// ---------------------------------------------------------------------------
static int export_all_game_text_live() {
    fs::path root;
    for (const auto& r : candidate_roots()) {
        std::error_code ec;
        if (fs::exists(r / "game.toml", ec)) { root = r; break; }
    }
    if (root.empty()) {
        const char* base = SDL_GetBasePath();
        root = base ? fs::path(base) : fs::current_path();
    }
    fs::path exp_dir = root / "exported_text";
    std::error_code ec;
    fs::create_directories(exp_dir, ec);

    int live_count = 0;
    {
        std::lock_guard<std::mutex> lk(g_trans_mtx);
        maybe_reload_translations_locked(true);
        fs::path live_tsv = exp_dir / "live_captured_strings.tsv";
        std::ofstream out(live_tsv, std::ios::binary);
        if (out) {
            const uint8_t bom[3] = {0xEF, 0xBB, 0xBF};
            out.write(reinterpret_cast<const char*>(bom), 3);
            out << "hash\ten\tru\tuk\n";
            for (const auto& kv : g_live_captured) {
                char hbuf[24];
                std::snprintf(hbuf, sizeof(hbuf), "%016llx", static_cast<unsigned long long>(kv.first));
                std::string esc_en;
                for (uint8_t b : kv.second) {
                    if (b == '\n') esc_en += "\\n";
                    else if (b == '\t') esc_en += ' ';
                    else if (b == 0xB1) esc_en += "{TRI}";
                    else if (b == 0xB2) esc_en += "{CIR}";
                    else if (b == 0xB3) esc_en += "{CRS}";
                    else if (b == 0xB4) esc_en += "{SQR}";
                    else esc_en += static_cast<char>(b);
                }
                std::string ru, uk;
                auto it = g_trans_by_hash.find(kv.first);
                if (it != g_trans_by_hash.end()) {
                    ru = it->second.tr[0];
                    uk = it->second.tr[1];
                }
                for (auto* s : {&ru, &uk}) {
                    std::string tmp;
                    for (char c : *s) {
                        if (c == '\n') tmp += "\\n";
                        else if (c == '\t') tmp += ' ';
                        else tmp += c;
                    }
                    *s = std::move(tmp);
                }
                out << hbuf << '\t' << esc_en << '\t' << ru << '\t' << uk << '\n';
                ++live_count;
            }
        }
    }

    int static_count = 0;
    fs::path main_tsv = exp_dir / "thousand_arms_all_strings.tsv";
    if (fs::exists(main_tsv, ec)) {
        std::ifstream fp(main_tsv, std::ios::binary);
        std::string line;
        while (std::getline(fp, line)) ++static_count;
        if (static_count > 0) --static_count;
    }
    return static_count > 0 ? static_count : live_count;
}

// ---------------------------------------------------------------------------
// TCP Debug Command: {"cmd":"mod_cmd","name":"tapc_status","args":"..."}
// ---------------------------------------------------------------------------
static int tapc_debug_cmd(const char* args, char* reply, int cap) {
    if (args && std::strncmp(args, "lang:", 5) == 0) {
        text_xlate_set_language(args + 5);
        sync_string_slots_for_lang(args + 5);
    } else if (args && std::strcmp(args, "export") == 0) {
        const int n = export_all_game_text_live();
        return std::snprintf(reply, static_cast<size_t>(cap), "{\"exported\":%d}", n);
    }
    char lbuf[32] = {};
    text_xlate_get_language(lbuf, sizeof(lbuf));
    size_t table_sz = 0, cap_sz = 0;
    {
        std::lock_guard<std::mutex> lk(g_trans_mtx);
        maybe_reload_translations_locked();
        table_sz = g_trans_by_hash.size();
        cap_sz = g_live_captured.size();
    }
    return std::snprintf(
        reply, static_cast<size_t>(cap),
        "{\"lang\":\"%s\",\"table_entries\":%zu,\"live_captured\":%zu,"
        "\"glyph_hits\":%llu,\"vwf_rasters\":%llu,\"tex_swaps\":%llu,"
        "\"string_seen\":%llu,\"string_subs\":%llu,"
        "\"title_cursor\":%d,\"title_exit_draws\":%llu}",
        lbuf, table_sz, cap_sz,
        static_cast<unsigned long long>(g_glyph_override_hits.load()),
        static_cast<unsigned long long>(g_vwf_raster_calls.load()),
        static_cast<unsigned long long>(g_tex_swap_hits.load()),
        static_cast<unsigned long long>(g_string_seen_calls.load()),
        static_cast<unsigned long long>(g_string_sub_hits.load()),
        g_title_last_cursor.load(),
        static_cast<unsigned long long>(g_title_draw_frames.load()));
}

// ---------------------------------------------------------------------------
// Static Registration at Process Startup
// ---------------------------------------------------------------------------
PSX_MOD_CONSTRUCTOR(tapc_register_plugin) {
    static const uint32_t kGuardStrLen[2]      = {0x14800003u, 0x00002821u};
    static const uint32_t kGuardParseLine[2]   = {0x27BDFFD0u, 0xAFB1001Cu};
    static const uint32_t kGuardStrTex[2]      = {0x27BDFFB8u, 0xAFB20038u};
    static const uint32_t kGuardGlyph[2]       = {0x27BDFFF8u, 0xAFA20000u};
    static const uint32_t kGuardRaster[2]      = {0x27BDFFC0u, 0xAFB1001Cu};
    static const uint32_t kGuardPolyFT4[2]     = {0x27BDFFE0u, 0xAFB00010u};
    static const uint32_t kGuardStrSlot[2]     = {0x27BDFFE8u, 0x2C82000Au};
    static const uint32_t kGuardAniBind[2]     = {0x27BDFFD8u, 0xAFB10014u};
    static const uint32_t kGuardUploadTex[2]   = {0x27BDFFC8u, 0xAFB3001Cu};
    static const uint32_t kGuardUploadBlock[2] = {0x27BDFFD0u, 0xAFB00020u};
    static const uint32_t kGuardLoadCell[2]    = {0x27BDFFD0u, 0xAFB00018u};
    static const uint32_t kGuardMapUnlock[2]   = {0x27BDFFE8u, 0xAFBF0010u};
    static const uint32_t kGuardDrawSync[2]    = {0x3C028005u, 0x9042469Au};
    static const uint32_t kGuardPadRead[2]     = {0x27BDFFE0u, 0xAFB00010u};
    static const uint32_t kGuardAnimDraw[2]    = {0x27BDFFD0u, 0xAFB30024u};
    static const uint32_t kGuardSprtStr[2]     = {0x27BDFFC0u, 0xAFB60030u};

    (void)func_override_add_guarded("tapc.ft_strlen",       0x8002030Cu, override_ft_strlen_visible,     kGuardStrLen,      2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ft_parseline",    0x800203D8u, override_ft_parse_line,         kGuardParseLine,   2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ft_string_tex",   0x800205D8u, override_ft_set_string_texture, kGuardStrTex,      2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.cyrillic_glyph",  0x80020ACCu, override_ft_get_glyph,          kGuardGlyph,       2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ft_raster",       0x80020B50u, override_ft_rasterize_vram,     kGuardRaster,      2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ft_polyft4",      0x8002110Cu, override_ft_draw_poly_ft4,      kGuardPolyFT4,     2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ft_strslot",      0x80021320u, override_ft_set_string_slot,    kGuardStrSlot,     2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ani_bind",        0x8001B960u, override_ani_bind,              kGuardAniBind,     2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ani_uploadtex",   0x8001CE68u, override_ani_upload_tex,        kGuardUploadTex,   2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ani_uploadblock", 0x8001CF8Cu, override_ani_load_cell_block,   kGuardUploadBlock, 2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.ani_loadcell",    0x8001D13Cu, override_ani_load_cell_block,   kGuardLoadCell,    2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.map_unlock",      0x8008B32Cu, override_map_unlock_player,     kGuardMapUnlock,   2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.draw_sync",       0x80033FE4u, override_draw_sync,             kGuardDrawSync,    2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.title_pad",       0x8001B1A0u, override_title_pad_read,        kGuardPadRead,     2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.title_draw",      0x80024B48u, override_title_draw_anim,       kGuardAnimDraw,    2, FO_CREDIT_SELF);
    (void)func_override_add_guarded("tapc.sprt_str",        0x8002C0A8u, override_sprt_draw_string,      kGuardSprtStr,     2, FO_CREDIT_SELF);
    func_override_install();

    (void)psx_mod_register_session_reset_plugin("tapc.session_reset", tapc_session_reset);
    (void)psx_mod_register_vblank_plugin("tapc.fmv_pgxp_guard", tapc_vblank_tick);
    psx_tapc_set_export_text_handler(export_all_game_text_live);
    (void)psx_mod_register_command("tapc_status", tapc_debug_cmd);
#ifdef __ANDROID__
    /* Eagerly allocate Expansion-1 guest arenas before frame 0 so
     * psx_mod_memory_layout_cookie() stays constant across FMVs, Title Screen,
     * and gameplay (preventing Rewind / save-state layout-cookie mismatches). */
    ensure_guest_arenas_initialized();
#endif
}

} // namespace
