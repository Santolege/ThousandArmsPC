#include "tapc_hd_title.h"
#include "tapc_qol.h"

#include "host_overlay.h"
#include "memcard.h"
#include "psx_sdl.h"
#include "text_xlate.h"

#if defined(PSX_GLES3) || defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(PSX_SDL3)
#include <SDL3/SDL_opengl.h>
#else
#include <SDL_opengl.h>
#endif

#include "stb_image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace tapc {
namespace {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Shared Frame State (written by CPU thread, read by GL present thread)
// ---------------------------------------------------------------------------
struct TitleFrameSnapshot {
    bool active = false;
    int32_t title_state = 0;
    int16_t logo_dy = 48;
    float fade_alpha = 1.0f;
    bool show_press_start = false;
    bool show_menu = false;
    bool show_copyright = false;
    int menu_row = 0;
    char lang[16] = "en";
    uint64_t last_update_ms = 0;
    uint64_t first_active_ms = 0;
};

struct McUiState {
    bool active = false;
    McPhase phase = McPhase::Checking;
    int selected_slot = 0; // 0 = Slot 1, 1 = Slot 2
    int selected_file = 0; // 0..2 = FileNo.1..3
    int confirm_yes = 1;   // 1 = Yes, 0 = No
    std::string prompt_utf8;
    char lang[16] = "en";
    uint64_t last_update_ms = 0;
    uint64_t first_active_ms = 0;
};

struct HdBannerState {
    bool active = false;
    HdBannerKind kind = HdBannerKind::None;
    std::string subtitle;
    uint64_t start_ms = 0;
    uint64_t end_ms = 0;
};

struct HdPortraitState {
    bool active = false;
    std::string char_id;
    uint64_t start_ms = 0;
    uint64_t end_ms = 0;
};

std::mutex g_state_mtx;
TitleFrameSnapshot g_live;
TitleFrameSnapshot g_pending;
bool g_has_pending = false;
McUiState g_mc;
HdBannerState g_banner;
HdPortraitState g_portrait;
std::atomic<bool> g_is_active{false};
std::atomic<bool> g_mc_active{false};
std::atomic<bool> g_overlay_active{false};
std::atomic<int> g_idle_vblanks{0};

static uint64_t now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// ---------------------------------------------------------------------------
// Minimal GL 3.3 Core Function Table (loaded via SDL_GL_GetProcAddress)
// ---------------------------------------------------------------------------
#if !defined(PSX_GLES3) && !defined(__ANDROID__)
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING 0x8894
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE 0x84E0
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_BLEND_SRC_RGB
#define GL_BLEND_SRC_RGB 0x80C9
#endif
#ifndef GL_BLEND_DST_RGB
#define GL_BLEND_DST_RGB 0x80C8
#endif
#ifndef GL_BLEND_SRC_ALPHA
#define GL_BLEND_SRC_ALPHA 0x80CB
#endif
#ifndef GL_BLEND_DST_ALPHA
#define GL_BLEND_DST_ALPHA 0x80CA
#endif

using PFN_glCreateShader           = GLuint (APIENTRY *)(GLenum);
using PFN_glShaderSource           = void   (APIENTRY *)(GLuint, GLsizei, const GLchar *const *, const GLint *);
using PFN_glCompileShader          = void   (APIENTRY *)(GLuint);
using PFN_glGetShaderiv            = void   (APIENTRY *)(GLuint, GLenum, GLint *);
using PFN_glDeleteShader           = void   (APIENTRY *)(GLuint);
using PFN_glCreateProgram          = GLuint (APIENTRY *)(void);
using PFN_glAttachShader           = void   (APIENTRY *)(GLuint, GLuint);
using PFN_glLinkProgram            = void   (APIENTRY *)(GLuint);
using PFN_glGetProgramiv           = void   (APIENTRY *)(GLuint, GLenum, GLint *);
using PFN_glDeleteProgram          = void   (APIENTRY *)(GLuint);
using PFN_glUseProgram             = void   (APIENTRY *)(GLuint);
using PFN_glGetUniformLocation     = GLint  (APIENTRY *)(GLuint, const GLchar *);
using PFN_glUniform4f              = void   (APIENTRY *)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using PFN_glUniform1f              = void   (APIENTRY *)(GLint, GLfloat);
using PFN_glUniform1i              = void   (APIENTRY *)(GLint, GLint);
using PFN_glGenVertexArrays        = void   (APIENTRY *)(GLsizei, GLuint *);
using PFN_glBindVertexArray        = void   (APIENTRY *)(GLuint);
using PFN_glDeleteVertexArrays     = void   (APIENTRY *)(GLsizei, const GLuint *);
using PFN_glGenBuffers             = void   (APIENTRY *)(GLsizei, GLuint *);
using PFN_glBindBuffer             = void   (APIENTRY *)(GLenum, GLuint);
using PFN_glBufferData             = void   (APIENTRY *)(GLenum, ptrdiff_t, const void *, GLenum);
using PFN_glDeleteBuffers          = void   (APIENTRY *)(GLsizei, const GLuint *);
using PFN_glEnableVertexAttribArray = void  (APIENTRY *)(GLuint);
using PFN_glVertexAttribPointer    = void   (APIENTRY *)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
using PFN_glActiveTexture          = void   (APIENTRY *)(GLenum);
using PFN_glGenerateMipmap         = void   (APIENTRY *)(GLenum);
using PFN_glBlendFuncSeparate      = void   (APIENTRY *)(GLenum, GLenum, GLenum, GLenum);

struct GlProcs {
    bool loaded = false;
    bool ok = false;
    PFN_glCreateShader            CreateShader = nullptr;
    PFN_glShaderSource            ShaderSource = nullptr;
    PFN_glCompileShader           CompileShader = nullptr;
    PFN_glGetShaderiv             GetShaderiv = nullptr;
    PFN_glDeleteShader            DeleteShader = nullptr;
    PFN_glCreateProgram           CreateProgram = nullptr;
    PFN_glAttachShader            AttachShader = nullptr;
    PFN_glLinkProgram             LinkProgram = nullptr;
    PFN_glGetProgramiv            GetProgramiv = nullptr;
    PFN_glDeleteProgram           DeleteProgram = nullptr;
    PFN_glUseProgram              UseProgram = nullptr;
    PFN_glGetUniformLocation      GetUniformLocation = nullptr;
    PFN_glUniform4f               Uniform4f = nullptr;
    PFN_glUniform1f               Uniform1f = nullptr;
    PFN_glUniform1i               Uniform1i = nullptr;
    PFN_glGenVertexArrays         GenVertexArrays = nullptr;
    PFN_glBindVertexArray         BindVertexArray = nullptr;
    PFN_glDeleteVertexArrays      DeleteVertexArrays = nullptr;
    PFN_glGenBuffers              GenBuffers = nullptr;
    PFN_glBindBuffer              BindBuffer = nullptr;
    PFN_glBufferData              BufferData = nullptr;
    PFN_glDeleteBuffers           DeleteBuffers = nullptr;
    PFN_glEnableVertexAttribArray EnableVertexAttribArray = nullptr;
    PFN_glVertexAttribPointer     VertexAttribPointer = nullptr;
    PFN_glActiveTexture           ActiveTexture = nullptr;
    PFN_glGenerateMipmap          GenerateMipmap = nullptr;
    PFN_glBlendFuncSeparate       BlendFuncSeparate = nullptr;
};

static GlProcs g_gl;

template <typename Fn>
static bool load_proc(Fn& dst, const char* name) {
    dst = reinterpret_cast<Fn>(SDL_GL_GetProcAddress(name));
    return dst != nullptr;
}

static bool ensure_gl_procs() {
    if (g_gl.loaded) return g_gl.ok;
    g_gl.loaded = true;
    bool all = true;
    all &= load_proc(g_gl.CreateShader,            "glCreateShader");
    all &= load_proc(g_gl.ShaderSource,            "glShaderSource");
    all &= load_proc(g_gl.CompileShader,           "glCompileShader");
    all &= load_proc(g_gl.GetShaderiv,             "glGetShaderiv");
    all &= load_proc(g_gl.DeleteShader,            "glDeleteShader");
    all &= load_proc(g_gl.CreateProgram,           "glCreateProgram");
    all &= load_proc(g_gl.AttachShader,            "glAttachShader");
    all &= load_proc(g_gl.LinkProgram,             "glLinkProgram");
    all &= load_proc(g_gl.GetProgramiv,            "glGetProgramiv");
    all &= load_proc(g_gl.DeleteProgram,           "glDeleteProgram");
    all &= load_proc(g_gl.UseProgram,              "glUseProgram");
    all &= load_proc(g_gl.GetUniformLocation,      "glGetUniformLocation");
    all &= load_proc(g_gl.Uniform4f,               "glUniform4f");
    all &= load_proc(g_gl.Uniform1f,               "glUniform1f");
    all &= load_proc(g_gl.Uniform1i,               "glUniform1i");
    all &= load_proc(g_gl.GenVertexArrays,         "glGenVertexArrays");
    all &= load_proc(g_gl.BindVertexArray,         "glBindVertexArray");
    all &= load_proc(g_gl.DeleteVertexArrays,      "glDeleteVertexArrays");
    all &= load_proc(g_gl.GenBuffers,              "glGenBuffers");
    all &= load_proc(g_gl.BindBuffer,              "glBindBuffer");
    all &= load_proc(g_gl.BufferData,              "glBufferData");
    all &= load_proc(g_gl.DeleteBuffers,           "glDeleteBuffers");
    all &= load_proc(g_gl.EnableVertexAttribArray, "glEnableVertexAttribArray");
    all &= load_proc(g_gl.VertexAttribPointer,     "glVertexAttribPointer");
    all &= load_proc(g_gl.ActiveTexture,           "glActiveTexture");
    all &= load_proc(g_gl.GenerateMipmap,          "glGenerateMipmap");
    all &= load_proc(g_gl.BlendFuncSeparate,       "glBlendFuncSeparate");
    g_gl.ok = all;
    return g_gl.ok;
}
#endif

// ---------------------------------------------------------------------------
// Asset Path Lookup, GPU Texture Cache & Win32 HD TrueType Text Cache
// ---------------------------------------------------------------------------
struct CachedTex {
    GLuint id = 0;
    int w = 0;
    int h = 0;
    bool tried = false;
};

static std::unordered_map<std::string, CachedTex> g_portrait_cache;

struct GlResources {
    void* ctx = nullptr;
    GLuint prog = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLint u_rect = -1;
    GLint u_uv = -1;
    GLint u_color = -1;
    GLint u_tex = -1;
    GLint u_sheen = -1;
    CachedTex bg;
    CachedTex logo;
    CachedTex text;
    CachedTex mc_bg;
    CachedTex mc_card_active;
    CachedTex mc_card_empty;
    CachedTex mc_panel_file;
    CachedTex mc_panel_file_sel;
    CachedTex mc_panel_slot_sel;
    CachedTex mc_panel_prompt;
    std::string loaded_lang;
    std::unordered_map<std::string, CachedTex> dynamic_text_cache;
    bool init_failed = false;
};

static GlResources g_res;

static fs::path find_hd_assets_dir() {
    std::vector<fs::path> roots;
#ifdef _WIN32
    wchar_t exe_buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        fs::path exe_dir = fs::path(exe_buf).parent_path();
        roots.push_back(exe_dir);
        roots.push_back(exe_dir.parent_path());
    }
#endif
    std::error_code ec;
    roots.push_back(fs::current_path(ec));
    for (const auto& r : roots) {
        if (r.empty()) continue;
        fs::path cand = r / "assets" / "title_hd";
        if (fs::is_directory(cand, ec)) return cand;
    }
    return {};
}

static bool load_png_texture(const fs::path& path, CachedTex& out) {
    out.tried = true;
    std::ifstream fp(path, std::ios::binary | std::ios::ate);
    if (!fp) return false;
    const std::streamoff sz = fp.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) return false;
    std::vector<unsigned char> buf(static_cast<size_t>(sz));
    fp.seekg(0, std::ios::beg);
    if (!fp.read(reinterpret_cast<char*>(buf.data()), sz)) return false;

    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(0);
    unsigned char* pixels = stbi_load_from_memory(
        buf.data(), static_cast<int>(buf.size()), &w, &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return false;
    }
    if (out.id != 0) {
        glDeleteTextures(1, &out.id);
        out.id = 0;
    }
    GLuint tid = 0;
    glGenTextures(1, &tid);
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
#if !defined(PSX_GLES3) && !defined(__ANDROID__)
    g_gl.GenerateMipmap(GL_TEXTURE_2D);
#else
    glGenerateMipmap(GL_TEXTURE_2D);
#endif
    stbi_image_free(pixels);

    out.id = tid;
    out.w = w;
    out.h = h;
    return true;
}

static void reset_gl_resources_handles() {
    g_res = GlResources{};
}

// ---------------------------------------------------------------------------
// Cached Win32 Antialiased HD TrueType Text Renderer (All 11 Languages!)
// ---------------------------------------------------------------------------
static const CachedTex* get_or_render_hd_text(const std::string& utf8,
                                              int box_w, int box_h,
                                              int font_px,
                                              uint8_t cr, uint8_t cg, uint8_t cb,
                                              bool center_align,
                                              const std::string& lang) {
#if defined(_WIN32) && !defined(PSX_GLES3) && !defined(__ANDROID__)
    if (utf8.empty() || box_w <= 0 || box_h <= 0) return nullptr;
    char key_buf[128];
    std::snprintf(key_buf, sizeof(key_buf), "%d|%d|%d|%u,%u,%u|%d|%s|",
                  box_w, box_h, font_px, cr, cg, cb, center_align ? 1 : 0, lang.c_str());
    std::string key = std::string(key_buf) + utf8;
    auto it = g_res.dynamic_text_cache.find(key);
    if (it != g_res.dynamic_text_cache.end()) {
        return &it->second;
    }
    if (g_res.dynamic_text_cache.size() >= 64) {
        for (auto& kv : g_res.dynamic_text_cache) {
            if (kv.second.id != 0) glDeleteTextures(1, &kv.second.id);
        }
        g_res.dynamic_text_cache.clear();
    }

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return nullptr;
    std::wstring wtext(static_cast<size_t>(wlen - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, wtext.data(), wlen - 1);

    const wchar_t* face = L"Georgia";
    if (lang == "zh_tw") face = L"Microsoft JhengHei";
    else if (lang == "zh_cn") face = L"Microsoft YaHei";
    else if (lang == "ko") face = L"Malgun Gothic";

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = box_w;
    bmi.bmiHeader.biHeight = -box_h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dib_bits = nullptr;
    HDC hdc = CreateCompatibleDC(nullptr);
    HBITMAP hbm = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
    if (!hbm || !dib_bits) {
        if (hbm) DeleteObject(hbm);
        DeleteDC(hdc);
        return nullptr;
    }
    HGDIOBJ old_bm = SelectObject(hdc, hbm);
    HFONT hfont = CreateFontW(-font_px, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    HGDIOBJ old_font = SelectObject(hdc, hfont);

    std::memset(dib_bits, 0, static_cast<size_t>(box_w) * static_cast<size_t>(box_h) * 4u);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    UINT flags = DT_WORDBREAK | DT_NOPREFIX | (center_align ? DT_CENTER : DT_LEFT);
    RECT calc_rc{12, 0, box_w - 12, box_h};
    int text_h = DrawTextW(hdc, wtext.c_str(), -1, &calc_rc, flags | DT_CALCRECT);
    int top_y = std::max(4, (box_h - text_h) / 2);
    RECT draw_rc{12, top_y, box_w - 12, box_h - 4};
    DrawTextW(hdc, wtext.c_str(), -1, &draw_rc, flags);
    GdiFlush();

    // Build crisp RGBA buffer with a clean 2px soft dark drop shadow + tinted text
    const size_t npix = static_cast<size_t>(box_w) * static_cast<size_t>(box_h);
    std::vector<uint8_t> cov(npix, 0);
    const uint8_t* src = reinterpret_cast<const uint8_t*>(dib_bits);
    for (size_t i = 0; i < npix; ++i) {
        cov[i] = src[i * 4 + 1]; // green channel = clean antialiased coverage
    }

    SelectObject(hdc, old_font);
    DeleteObject(hfont);
    SelectObject(hdc, old_bm);
    DeleteObject(hbm);
    DeleteDC(hdc);

    std::vector<uint8_t> rgba(npix * 4u, 0);
    for (int y = 0; y < box_h; ++y) {
        for (int x = 0; x < box_w; ++x) {
            const uint8_t fg_a = cov[static_cast<size_t>(y) * box_w + x];
            // Soft drop shadow sampled from (x-2, y-2)
            uint8_t sh_a = 0;
            if (x >= 2 && y >= 2) {
                sh_a = static_cast<uint8_t>((static_cast<int>(cov[static_cast<size_t>(y - 2) * box_w + (x - 2)]) * 195) / 255);
            }
            const float fa = fg_a / 255.0f;
            const float sa = sh_a / 255.0f;
            const float out_a = fa + sa * (1.0f - fa);
            if (out_a > 0.001f) {
                const float r = (cr * fa + 8.0f * sa * (1.0f - fa)) / out_a;
                const float g = (cg * fa + 10.0f * sa * (1.0f - fa)) / out_a;
                const float b = (cb * fa + 24.0f * sa * (1.0f - fa)) / out_a;
                const size_t idx = (static_cast<size_t>(y) * box_w + x) * 4u;
                rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r, 0.0f, 255.0f));
                rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g, 0.0f, 255.0f));
                rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b, 0.0f, 255.0f));
                rgba[idx + 3] = static_cast<uint8_t>(std::clamp(out_a * 255.0f, 0.0f, 255.0f));
            }
        }
    }

    GLuint tid = 0;
    glGenTextures(1, &tid);
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, box_w, box_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

    if (g_res.dynamic_text_cache.size() >= 48) {
        for (auto& kv : g_res.dynamic_text_cache) {
            if (kv.second.id) glDeleteTextures(1, &kv.second.id);
        }
        g_res.dynamic_text_cache.clear();
    }
    CachedTex tex{tid, box_w, box_h, true};
    auto res = g_res.dynamic_text_cache.emplace(std::move(key), tex);
    return &res.first->second;
#else
    (void)utf8; (void)box_w; (void)box_h; (void)font_px;
    (void)cr; (void)cg; (void)cb; (void)center_align; (void)lang;
    return nullptr;
#endif
}

// ---------------------------------------------------------------------------
// Localized UI Labels for the HD Memory Card & Load/Save Screen (11 Languages)
// ---------------------------------------------------------------------------
struct McLabels {
    const char* file_prefix;
    const char* empty_file;
    const char* slot_word;
    const char* saved_data;
    const char* no_card;
    const char* yes_word;
    const char* no_word;
};

static McLabels get_mc_labels(const std::string& lang) {
    if (lang == "ru")    return {"Файл №",     "~ ПУСТОЙ ФАЙЛ ~",      "СЛОТ",   "Сохранение Thousand Arms", "Нет карты",     "ДА",  "НЕТ"};
    if (lang == "uk")    return {"Файл №",     "~ ПОРОЖНІЙ ФАЙЛ ~",    "СЛОТ",   "Збереження Thousand Arms", "Немає картки",  "ТАК", "НІ"};
    if (lang == "fr")    return {"Fichier n°", "~ FICHIER VIDE ~",     "PORT",   "Sauvegarde Thousand Arms", "Aucune carte",  "OUI", "NON"};
    if (lang == "de")    return {"Datei Nr.",  "~ LEERE DATEI ~",      "SLOT",   "Spielstand Thousand Arms", "Keine Karte",   "JA",  "NEIN"};
    if (lang == "it")    return {"File n.",    "~ FILE VUOTO ~",       "SLOT",   "Salvataggio Thousand Arms","Nessuna scheda","SÌ",  "NO"};
    if (lang == "es")    return {"Archivo n.º","~ ARCHIVO VACÍO ~",    "RANURA", "Partida Thousand Arms",    "Sin tarjeta",   "SÍ",  "NO"};
    if (lang == "pl")    return {"Plik nr ",   "~ PUSTY PLIK ~",       "SLOT",   "Zapis Thousand Arms",      "Brak karty",    "TAK", "NIE"};
    if (lang == "zh_tw") return {"存檔 ",       "~ 空存檔 ~",           "插槽",   "Thousand Arms 存檔資料",    "無記憶卡",       "是",  "否"};
    if (lang == "zh_cn") return {"存档 ",       "~ 空存档 ~",           "插槽",   "Thousand Arms 存档数据",    "无记忆卡",       "是",  "否"};
    if (lang == "ko")    return {"파일 ",       "~ 빈 파일 ~",          "슬롯",   "Thousand Arms 저장 데이터",  "카드 없음",      "예",  "아니오"};
    return                      {"File No.",   "~ EMPTY FILE ~",       "SLOT",   "Thousand Arms Save Data",  "No Card",       "YES", "NO"};
}

// Parse real PS1 Memory Card directory (blocks 1..15) for Thousand Arms saves (File 1..3)
struct McSlotFileInfo {
    bool exists = false;
    std::string label;
};

static std::array<McSlotFileInfo, 3> read_real_memcard_files(int slot, const McLabels& labels) {
    std::array<McSlotFileInfo, 3> out{};
    if (slot < 0 || slot > 1 || !memcard_is_present(slot)) return out;

    uint8_t dir_buf[16 * 128] = {};
    if (!memcard_debug_read_buffer(slot, 0u, sizeof(dir_buf), dir_buf)) return out;
    if (dir_buf[0] != 'M' || dir_buf[1] != 'C') return out;

    int next_fallback = 0;
    for (int blk = 1; blk <= 15; ++blk) {
        const uint8_t* ent = dir_buf + blk * 128;
        const uint8_t state = ent[0];
        if (state != 0x51u) continue; // 0x51 = first/single block in use
        char fname[22] = {};
        std::memcpy(fname, ent + 10, 20);
        // Thousand Arms USA save filenames: BASLUS-00845... (or SLUS-00858 Disc 2)
        if (std::strstr(fname, "00845") == nullptr && std::strstr(fname, "00858") == nullptr) {
            continue;
        }
        int fidx = -1;
        // Check trailing digit '0'/'1'/'2' or '1'/'2'/'3'
        size_t flen = std::strlen(fname);
        if (flen > 0) {
            char last = fname[flen - 1];
            if (last >= '1' && last <= '3') fidx = last - '1';
            else if (last >= '0' && last <= '2') fidx = last - '0';
        }
        if (fidx < 0 || fidx > 2 || out[fidx].exists) {
            while (next_fallback < 3 && out[next_fallback].exists) ++next_fallback;
            if (next_fallback >= 3) continue;
            fidx = next_fallback++;
        }
        out[fidx].exists = true;
        out[fidx].label = labels.saved_data;
    }
    return out;
}

static bool ensure_gl_resources() {
    void* cur_ctx = SDL_GL_GetCurrentContext();
    if (cur_ctx != g_res.ctx) {
        reset_gl_resources_handles();
        g_res.ctx = cur_ctx;
    }
    if (g_res.init_failed) return false;
    if (g_res.prog != 0) return true;

#if !defined(PSX_GLES3) && !defined(__ANDROID__)
    if (!ensure_gl_procs()) {
        g_res.init_failed = true;
        return false;
    }
    const char* vs_src =
        "#version 330 core\n"
        "layout(location=0) in vec2 aPos;\n"
        "uniform vec4 uRect;\n" // (x0, y0, w, h) in NDC [-1..1], top-down
        "uniform vec4 uUv;\n"   // (u0, v0, du, dv)
        "out vec2 vUv;\n"
        "void main() {\n"
        "  vec2 p = vec2(uRect.x + aPos.x * uRect.z, uRect.y - aPos.y * uRect.w);\n"
        "  gl_Position = vec4(p, 0.0, 1.0);\n"
        "  vUv = vec2(uUv.x + aPos.x * uUv.z, uUv.y + aPos.y * uUv.w);\n"
        "}\n";
    const char* fs_src =
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "uniform sampler2D uTex;\n"
        "uniform vec4 uColor;\n"
        "uniform float uSheen;\n" // < 0 = off, 0..1 = diagonal shimmer sweep across opaque pixels
        "out vec4 FragColor;\n"
        "void main() {\n"
        "  vec4 c = texture(uTex, vUv) * uColor;\n"
        "  if (uSheen >= 0.0 && c.a > 0.15) {\n"
        "    float diag = vUv.x * 0.82 + vUv.y * 0.35;\n"
        "    float center = mix(-0.22, 1.38, uSheen);\n"
        "    float band = exp(-pow((diag - center) * 9.5, 2.0));\n"
        "    float core = exp(-pow((diag - center) * 24.0, 2.0));\n"
        "    vec3 glint = vec3(1.0, 0.97, 0.88) * (band * 0.42 + core * 0.45);\n"
        "    c.rgb = min(vec3(1.0), c.rgb + glint * c.a);\n"
        "  }\n"
        "  FragColor = c;\n"
        "}\n";

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = g_gl.CreateShader(type);
        g_gl.ShaderSource(s, 1, &src, nullptr);
        g_gl.CompileShader(s);
        GLint ok = 0;
        g_gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            g_gl.DeleteShader(s);
            return 0;
        }
        return s;
    };

    GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) g_gl.DeleteShader(vs);
        if (fs) g_gl.DeleteShader(fs);
        g_res.init_failed = true;
        return false;
    }
    GLuint prog = g_gl.CreateProgram();
    g_gl.AttachShader(prog, vs);
    g_gl.AttachShader(prog, fs);
    g_gl.LinkProgram(prog);
    g_gl.DeleteShader(vs);
    g_gl.DeleteShader(fs);
    GLint ok = 0;
    g_gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        g_gl.DeleteProgram(prog);
        g_res.init_failed = true;
        return false;
    }

    static const float kQuad[12] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 1.0f,
    };
    GLuint vao = 0, vbo = 0;
    g_gl.GenVertexArrays(1, &vao);
    g_gl.GenBuffers(1, &vbo);
    g_gl.BindVertexArray(vao);
    g_gl.BindBuffer(GL_ARRAY_BUFFER, vbo);
    g_gl.BufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    g_gl.EnableVertexAttribArray(0);
    g_gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    g_gl.BindVertexArray(0);

    g_res.prog = prog;
    g_res.vao = vao;
    g_res.vbo = vbo;
    g_res.u_rect = g_gl.GetUniformLocation(prog, "uRect");
    g_res.u_uv = g_gl.GetUniformLocation(prog, "uUv");
    g_res.u_color = g_gl.GetUniformLocation(prog, "uColor");
    g_res.u_tex = g_gl.GetUniformLocation(prog, "uTex");
    g_res.u_sheen = g_gl.GetUniformLocation(prog, "uSheen");
    return true;
#else
    g_res.init_failed = true;
    return false;
#endif
}

static void draw_quad_px(int win_w, int win_h,
                         float x, float y, float w, float h,
                         float u0, float v0, float u1, float v1,
                         GLuint tex, float r, float g, float b, float a,
                         float sheen = -1.0f) {
#if !defined(PSX_GLES3) && !defined(__ANDROID__)
    if (tex == 0 || win_w <= 0 || win_h <= 0 || a <= 0.001f) return;
    const float ndc_x = (x / static_cast<float>(win_w)) * 2.0f - 1.0f;
    const float ndc_y = 1.0f - (y / static_cast<float>(win_h)) * 2.0f;
    const float ndc_w = (w / static_cast<float>(win_w)) * 2.0f;
    const float ndc_h = (h / static_cast<float>(win_h)) * 2.0f;

    glBindTexture(GL_TEXTURE_2D, tex);
    g_gl.Uniform4f(g_res.u_rect, ndc_x, ndc_y, ndc_w, ndc_h);
    g_gl.Uniform4f(g_res.u_uv, u0, v0, u1 - u0, v1 - v0);
    g_gl.Uniform4f(g_res.u_color, r, g, b, a);
    if (g_res.u_sheen >= 0) g_gl.Uniform1f(g_res.u_sheen, sheen);
    glDrawArrays(GL_TRIANGLES, 0, 6);
#else
    (void)win_w; (void)win_h; (void)x; (void)y; (void)w; (void)h;
    (void)u0; (void)v0; (void)u1; (void)v1; (void)tex;
    (void)r; (void)g; (void)b; (void)a; (void)sheen;
#endif
}

static std::string sanitize_lang_code(const char* raw) {
    if (!raw || !raw[0]) return "en";
    std::string s(raw);
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '-') c = '_';
    }
    static const char* kSupported[] = {
        "en", "ru", "uk", "fr", "de", "it", "es", "pl", "zh_tw", "zh_cn", "ko"
    };
    for (const char* ok : kSupported) {
        if (s == ok) return s;
    }
    if (s.rfind("ru", 0) == 0) return "ru";
    if (s.rfind("uk", 0) == 0 || s.rfind("ua", 0) == 0) return "uk";
    if (s.rfind("fr", 0) == 0) return "fr";
    if (s.rfind("de", 0) == 0) return "de";
    if (s.rfind("it", 0) == 0) return "it";
    if (s.rfind("es", 0) == 0) return "es";
    if (s.rfind("pl", 0) == 0) return "pl";
    if (s.rfind("zh_tw", 0) == 0 || s.rfind("zh_hant", 0) == 0) return "zh_tw";
    if (s.rfind("zh", 0) == 0) return "zh_cn";
    if (s.rfind("ko", 0) == 0) return "ko";
    return "en";
}

// ---------------------------------------------------------------------------
// OpenGL HUD Draw Callback (called once per presented frame under F10 menu)
// ---------------------------------------------------------------------------
static void hd_title_gl_draw(int width, int height, void* /*ctx*/) {
    // 100% LOCK-FREE FAST PATH: zero mutex locks, zero RAM reads, zero GL calls when idle!
    const bool title_on = g_is_active.load(std::memory_order_relaxed);
    const bool mc_on    = g_mc_active.load(std::memory_order_relaxed);
    const bool qol_on   = (tapc_qol_hud_any_active() != 0);
    const bool ov_on    = g_overlay_active.load(std::memory_order_relaxed);
    if (!title_on && !mc_on && !qol_on && !ov_on) return;
    if (width <= 0 || height <= 0) return;

    TapcHudToast toast{};
    TapcIntimacySnapshot intimacy{};
    TapcMinimapSnapshot minimap{};
    if (qol_on) {
        tapc_qol_get_toast(&toast);
        if (!title_on && !mc_on) {
            tapc_qol_get_intimacy(&intimacy);
            tapc_qol_get_minimap(&minimap);
        }
    }
    const bool hud_on = (toast.active != 0) || (intimacy.visible != 0) || (minimap.visible != 0);
    if (!title_on && !mc_on && !hud_on && !ov_on) return;

    TitleFrameSnapshot snap;
    McUiState mc_snap;
    bool draw_title = false;
    bool draw_mc = false;
    HdBannerState banner_snap;
    HdPortraitState portrait_snap;
    const uint64_t t_now = now_ms();
    {
        std::lock_guard<std::mutex> lk(g_state_mtx);
        if (title_on) {
            if (!g_live.active) {
                g_is_active.store(false, std::memory_order_relaxed);
            } else if (t_now > g_live.last_update_ms && (t_now - g_live.last_update_ms) > 280u) {
                g_live.active = false;
                g_is_active.store(false, std::memory_order_relaxed);
            } else {
                snap = g_live;
                draw_title = true;
            }
        }
        if (!draw_title && mc_on && g_mc.active) {
            mc_snap = g_mc;
            draw_mc = true;
        }
        if (g_banner.active) {
            if (g_banner.end_ms > 0 && t_now >= g_banner.end_ms) {
                g_banner.active = false;
            } else {
                banner_snap = g_banner;
            }
        }
        if (g_portrait.active) {
            if (g_portrait.end_ms > 0 && t_now >= g_portrait.end_ms) {
                g_portrait.active = false;
            } else {
                portrait_snap = g_portrait;
            }
        }
        g_overlay_active.store(g_banner.active || g_portrait.active, std::memory_order_relaxed);
    }
    const bool draw_hud = hud_on || banner_snap.active || portrait_snap.active;
    if (!draw_title && !draw_mc && !draw_hud) return;

#if !defined(PSX_GLES3) && !defined(__ANDROID__)
    // Smooth CPU-side fade-in for the HD Memory Card UI (ZERO glReadPixels stalls ->
    // 100% glitch-free, stutter-free SPU music!)
    float mc_fade = 1.0f;
    if (draw_mc) {
        const float mc_elapsed = static_cast<float>(t_now - mc_snap.first_active_ms) * 0.001f;
        mc_fade = std::clamp(mc_elapsed / 0.25f, 0.0f, 1.0f);
    }

    // Save all GL state we might touch so the game & F10 overlay have zero artifacts
    GLint prev_prog = 0, prev_vao = 0, prev_vbo = 0, prev_active_tex = GL_TEXTURE0;
    GLint prev_tex0 = 0, prev_vp[4] = {0, 0, width, height};
    GLint prev_blend_src_rgb = GL_ONE, prev_blend_dst_rgb = GL_ZERO;
    GLint prev_blend_src_a = GL_ONE, prev_blend_dst_a = GL_ZERO;
    GLint prev_unpack_align = 4;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_vbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glGetIntegerv(GL_BLEND_SRC_RGB, &prev_blend_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &prev_blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &prev_blend_src_a);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &prev_blend_dst_a);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_unpack_align);
    const GLboolean prev_blend   = glIsEnabled(GL_BLEND);
    const GLboolean prev_depth   = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean prev_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean prev_cull    = glIsEnabled(GL_CULL_FACE);
    const GLboolean prev_stencil = glIsEnabled(GL_STENCIL_TEST);

    if (!ensure_gl_resources()) {
        return;
    }

    g_gl.ActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);

    // =========================================================================
    // PATH A: 100% PURE HD ARTISTIC MEMORY CARD & LOAD/SAVE SCREEN
    // =========================================================================
    if (draw_mc) {
        if (!g_res.mc_bg.tried) {
            fs::path dir = find_hd_assets_dir();
            if (!dir.empty()) {
                load_png_texture(dir / "title_memcard_bg_hd.png", g_res.mc_bg);
                load_png_texture(dir / "mc_card_active.png", g_res.mc_card_active);
                load_png_texture(dir / "mc_card_empty.png", g_res.mc_card_empty);
                load_png_texture(dir / "mc_panel_file.png", g_res.mc_panel_file);
                load_png_texture(dir / "mc_panel_file_sel.png", g_res.mc_panel_file_sel);
                load_png_texture(dir / "mc_panel_slot_sel.png", g_res.mc_panel_slot_sel);
                load_png_texture(dir / "mc_panel_prompt.png", g_res.mc_panel_prompt);
            } else {
                g_res.mc_bg.tried = true;
            }
        }

        if (g_res.mc_bg.id != 0) {
            glViewport(0, 0, width, height);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_CULL_FACE);
            glDisable(GL_STENCIL_TEST);
            glEnable(GL_BLEND);
            g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

            g_gl.UseProgram(g_res.prog);
            g_gl.Uniform1i(g_res.u_tex, 0);
            g_gl.BindVertexArray(g_res.vao);

            const float t_sec = static_cast<float>(t_now % 1000000u) * 0.001f;
            const std::string lang = sanitize_lang_code(mc_snap.lang);
            const McLabels labels = get_mc_labels(lang);
            const bool slot0_present = (memcard_is_present(0) != 0);
            const bool slot1_present = (memcard_is_present(1) != 0);
            const auto files = read_real_memcard_files(mc_snap.selected_slot, labels);

            // 1. Full-window HD artistic Spirit Blacksmith forge backdrop (zero 240p pixels underneath!)
            draw_quad_px(width, height, 0.0f, 0.0f,
                         static_cast<float>(width), static_cast<float>(height),
                         0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_bg.id,
                         mc_fade, mc_fade, mc_fade, 1.0f);

            // Virtual 1280x720 centered coordinate scale
            const float unit = std::min(static_cast<float>(height) / 720.0f,
                                        static_cast<float>(width) / 1280.0f);
            const float cx = static_cast<float>(width) * 0.5f;
            const float cy_top = (static_cast<float>(height) - 720.0f * unit) * 0.5f;

            // 2. Three Ornate HD Save File Cards (Файл №1 / Файл №2 / Файл №3)
            const bool in_files = (mc_snap.phase == McPhase::FileSelect || mc_snap.phase == McPhase::Confirm);
            const float card_w = 940.0f * unit;
            const float card_h = 98.0f * unit;
            for (int i = 0; i < 3; ++i) {
                const bool is_sel = in_files && (mc_snap.selected_file == i);
                const float card_x = cx - card_w * 0.5f;
                const float card_y = cy_top + (34.0f + i * 102.0f) * unit;
                const float card_a = (in_files ? 1.0f : 0.80f) * mc_fade;
                const GLuint ptex = is_sel ? g_res.mc_panel_file_sel.id : g_res.mc_panel_file.id;
                draw_quad_px(width, height, card_x, card_y, card_w, card_h,
                             0.0f, 0.0f, 1.0f, 1.0f, ptex,
                             1.0f, 1.0f, 1.0f, card_a);

                // Crisp HD "Файл №1" / "File No.1" label on the left of the card
                char ftitle[48];
                std::snprintf(ftitle, sizeof(ftitle), "%s%d", labels.file_prefix, i + 1);
                const CachedTex* ft = get_or_render_hd_text(
                    ftitle, 280, 64, 30,
                    is_sel ? 255 : 235, is_sel ? 228 : 196, is_sel ? 148 : 122,
                    false, lang);
                if (ft && ft->id) {
                    const float tw = 240.0f * unit;
                    const float th = 56.0f * unit;
                    draw_quad_px(width, height,
                                 card_x + 28.0f * unit, card_y + (card_h - th) * 0.5f, tw, th,
                                 0.0f, 0.0f, 1.0f, 1.0f, ft->id,
                                 1.0f, 1.0f, 1.0f, (in_files ? 1.0f : 0.78f) * mc_fade);
                }

                // Crisp HD Save Data or "~ ПУСТОЙ ФАЙЛ ~" centered inside the card
                const bool cur_slot_present = (mc_snap.selected_slot == 0) ? slot0_present : slot1_present;
                if (cur_slot_present && mc_snap.phase != McPhase::Checking) {
                    const std::string body = files[i].exists ? files[i].label : std::string(labels.empty_file);
                    const uint8_t br = files[i].exists ? 248 : 175;
                    const uint8_t bg_c = files[i].exists ? 250 : 192;
                    const uint8_t bb = files[i].exists ? 255 : 225;
                    const CachedTex* bt = get_or_render_hd_text(body, 620, 64, 28, br, bg_c, bb, true, lang);
                    if (bt && bt->id) {
                        const float bw = 540.0f * unit;
                        const float bh = 56.0f * unit;
                        draw_quad_px(width, height,
                                     card_x + 260.0f * unit, card_y + (card_h - bh) * 0.5f, bw, bh,
                                     0.0f, 0.0f, 1.0f, 1.0f, bt->id,
                                     1.0f, 1.0f, 1.0f, (in_files ? 1.0f : 0.72f) * mc_fade);
                    }
                }
            }

            // 3. HD PlayStation Memory Card Icons (СЛОТ 1 & СЛОТ 2)
            const float slot_dx = 265.0f * unit;
            const float slot_base_y = cy_top + 382.0f * unit;
            for (int s = 0; s < 2; ++s) {
                const bool present = (s == 0) ? slot0_present : slot1_present;
                const bool selected = (mc_snap.selected_slot == s);
                const float scx = cx + (s == 0 ? -slot_dx : slot_dx);

                // Crisp HD "СЛОТ 1" / "СЛОТ 2" header above each card
                char stitle[48];
                std::snprintf(stitle, sizeof(stitle), "%s %d", labels.slot_word, s + 1);
                const CachedTex* st = get_or_render_hd_text(
                    stitle, 280, 56, 30,
                    selected ? 255 : 148, selected ? 236 : 168, selected ? 168 : 215,
                    true, lang);
                if (st && st->id) {
                    const float sw = 230.0f * unit;
                    const float sh = 46.0f * unit;
                    draw_quad_px(width, height,
                                 scx - sw * 0.5f, slot_base_y - 38.0f * unit, sw, sh,
                                 0.0f, 0.0f, 1.0f, 1.0f, st->id,
                                 1.0f, 1.0f, 1.0f, (selected ? 1.0f : 0.78f) * mc_fade);
                }

                // Luminous HD selection frame behind the selected Memory Card icon
                const float box_w = 196.0f * unit;
                const float box_h = 204.0f * unit;
                const float box_y = slot_base_y + 8.0f * unit;
                if (selected && !in_files && g_res.mc_panel_slot_sel.id) {
                    const float pulse = 0.88f + 0.12f * std::sin(t_sec * 5.0f);
                    draw_quad_px(width, height,
                                 scx - box_w * 0.5f, box_y, box_w, box_h,
                                 0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_slot_sel.id,
                                 1.0f, 1.0f, 1.0f, 0.85f * pulse * mc_fade);
                }

                // Artistic HD PlayStation Memory Card icon (active silver-gold or sleek empty silhouette)
                const CachedTex& icon = present ? g_res.mc_card_active : g_res.mc_card_empty;
                if (icon.id) {
                    const float hover_y = (selected && !in_files) ? (std::sin(t_sec * 2.4f) * 3.5f * unit - 3.0f * unit) : 0.0f;
                    const float icon_h = 186.0f * unit * (selected ? 1.03f : 0.96f);
                    const float icon_w = icon_h * (static_cast<float>(icon.w) / std::max(1, icon.h));
                    const float sheen_c = std::fmod(t_sec, 6.0f);
                    const float card_sheen = (selected && present && sheen_c >= 0.5f && sheen_c <= 1.3f)
                        ? ((sheen_c - 0.5f) / 0.8f) : -1.0f;
                    draw_quad_px(width, height,
                                 scx - icon_w * 0.5f,
                                 box_y + (box_h - icon_h) * 0.5f + hover_y,
                                 icon_w, icon_h,
                                 0.0f, 0.0f, 1.0f, 1.0f, icon.id,
                                 1.0f, 1.0f, 1.0f, (selected ? 1.0f : 0.82f) * mc_fade, card_sheen);
                }

                // Subtle HD "Нет карты" / "No Card" label on absent slot
                if (!present) {
                    const CachedTex* nt = get_or_render_hd_text(
                        labels.no_card, 260, 44, 21, 165, 178, 215, true, lang);
                    if (nt && nt->id) {
                        const float nw = 200.0f * unit;
                        const float nh = 34.0f * unit;
                        draw_quad_px(width, height,
                                     scx - nw * 0.5f, box_y + box_h * 0.5f - nh * 0.5f, nw, nh,
                                     0.0f, 0.0f, 1.0f, 1.0f, nt->id,
                                     1.0f, 1.0f, 1.0f, 0.85f * mc_fade);
                    }
                }
            }

            // 4. Ornate HD Bottom Dialog / Status Plaque + Crisp HD TrueType Prompt Text
            const float pr_w = 1040.0f * unit;
            const float pr_h = 106.0f * unit;
            const float pr_x = cx - pr_w * 0.5f;
            const float pr_y = cy_top + 602.0f * unit;
            if (g_res.mc_panel_prompt.id) {
                draw_quad_px(width, height, pr_x, pr_y, pr_w, pr_h,
                             0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_prompt.id,
                             1.0f, 1.0f, 1.0f, mc_fade);
            }
            if (!mc_snap.prompt_utf8.empty()) {
                const CachedTex* pt = get_or_render_hd_text(
                    mc_snap.prompt_utf8, 980, 96, 30, 248, 250, 255, true, lang);
                if (pt && pt->id) {
                    const float tw = 960.0f * unit;
                    const float th = 90.0f * unit;
                    draw_quad_px(width, height,
                                 cx - tw * 0.5f, pr_y + (pr_h - th) * 0.5f, tw, th,
                                 0.0f, 0.0f, 1.0f, 1.0f, pt->id,
                                 1.0f, 1.0f, 1.0f, mc_fade);
                }
            }
        }
    }

    // =========================================================================
    // PATH B: HD TITLE SCREEN RENDERER
    // =========================================================================
    const std::string lang = sanitize_lang_code(snap.lang);
    if (draw_title && (!g_res.bg.tried || !g_res.logo.tried || g_res.loaded_lang != lang)) {
        fs::path dir = find_hd_assets_dir();
        if (!dir.empty()) {
            if (!g_res.bg.tried)   load_png_texture(dir / "title_bg_hd.png", g_res.bg);
            if (!g_res.logo.tried) load_png_texture(dir / "title_logo_hd.png", g_res.logo);
            if (g_res.loaded_lang != lang) {
                g_res.loaded_lang = lang;
                if (!load_png_texture(dir / ("title_text_" + lang + ".png"), g_res.text)) {
                    load_png_texture(dir / "title_text_en.png", g_res.text);
                }
            }
        }
    }

    if (draw_title && g_res.bg.id != 0 && g_res.logo.id != 0) {
        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_STENCIL_TEST);
        glEnable(GL_BLEND);
        g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        g_gl.UseProgram(g_res.prog);
        g_gl.Uniform1i(g_res.u_tex, 0);
        g_gl.BindVertexArray(g_res.vao);

        const float elapsed_s = static_cast<float>(t_now - snap.first_active_ms) * 0.001f;
        const float entry_fade = std::clamp(elapsed_s / 0.30f, 0.0f, 1.0f);
        const float master_alpha = std::clamp(snap.fade_alpha * entry_fade, 0.0f, 1.0f);

        // 1. Aspect-cover HD Crossed Swords Background
        const float bg_aspect = (g_res.bg.h > 0)
            ? (static_cast<float>(g_res.bg.w) / static_cast<float>(g_res.bg.h))
            : (16.0f / 9.0f);
        const float win_aspect = static_cast<float>(width) / static_cast<float>(height);
        float bg_w = static_cast<float>(width);
        float bg_h = static_cast<float>(height);
        if (win_aspect > bg_aspect) {
            bg_h = bg_w / bg_aspect;
        } else {
            bg_w = bg_h * bg_aspect;
        }
        const float bg_x = (static_cast<float>(width) - bg_w) * 0.5f;
        const float bg_y = (static_cast<float>(height) - bg_h) * 0.5f;
        draw_quad_px(width, height, bg_x, bg_y, bg_w, bg_h,
                     0.0f, 0.0f, 1.0f, 1.0f, g_res.bg.id,
                     master_alpha, master_alpha, master_alpha, 1.0f);

        const float unit = std::min(static_cast<float>(height) / 720.0f,
                                    static_cast<float>(width) / 1280.0f);
        const float cx = static_cast<float>(width) * 0.5f;
        const float cy_base = static_cast<float>(height) * 0.5f;

        // 2. Animated Large HD Logo (48->0 slide-up + gentle vertical bobbing + 5s sheen sweep!)
        const float slide_frac = std::clamp(static_cast<float>(snap.logo_dy) / 48.0f, 0.0f, 1.0f);
        const float slide_px = slide_frac * 54.0f * unit;
        const float float_px = std::sin(elapsed_s * 1.7f) * 3.5f * unit;
        const float pop_scale = 0.96f + 0.04f * entry_fade;

        const float sheen_cycle = std::fmod(elapsed_s, 5.0f);
        const float logo_sheen = (sheen_cycle >= 0.40f && sheen_cycle <= 1.30f)
            ? ((sheen_cycle - 0.40f) / 0.90f)
            : -1.0f;

        const float logo_aspect = (g_res.logo.h > 0)
            ? (static_cast<float>(g_res.logo.w) / static_cast<float>(g_res.logo.h))
            : 2.04f;
        const float logo_w = 880.0f * unit * pop_scale;
        const float logo_h = logo_w / logo_aspect;
        const float logo_cy = cy_base - 150.0f * unit + slide_px + float_px;
        draw_quad_px(width, height,
                     cx - logo_w * 0.5f, logo_cy - logo_h * 0.5f, logo_w, logo_h,
                     0.0f, 0.0f, 1.0f, 1.0f, g_res.logo.id,
                     1.0f, 1.0f, 1.0f, master_alpha, logo_sheen);

        auto draw_text_row = [&](int row_idx, float center_y_px, float scale, float alpha) {
            if (g_res.text.id == 0 || alpha <= 0.001f) return;
            const float v0 = static_cast<float>(row_idx) / 9.0f;
            const float v1 = static_cast<float>(row_idx + 1) / 9.0f;
            const float rw = 1024.0f * scale * unit;
            const float rh = 64.0f * scale * unit;
            draw_quad_px(width, height,
                         cx - rw * 0.5f, center_y_px - rh * 0.5f, rw, rh,
                         0.0f, v0, 1.0f, v1, g_res.text.id,
                         1.0f, 1.0f, 1.0f, alpha * master_alpha);
        };

        // 3. Subtitle
        draw_text_row(0, logo_cy + logo_h * 0.5f + 16.0f * unit, 0.80f, 1.0f);

        // 4. PRESS START BUTTON
        if (snap.show_press_start) {
            const float pulse = 0.88f + 0.12f * std::sin(elapsed_s * 5.0f);
            draw_text_row(1, cy_base + 218.0f * unit, 0.88f, pulse);
        }

        // 5. Crisp HD 3-Row Menu
        if (snap.show_menu) {
            const float r0_y = cy_base + 162.0f * unit;
            const float r1_y = cy_base + 212.0f * unit;
            const float r2_y = cy_base + 262.0f * unit;
            const float sel_pulse = 0.96f + 0.04f * std::sin(elapsed_s * 6.0f);
            draw_text_row(snap.menu_row == 0 ? 2 : 3, r0_y, snap.menu_row == 0 ? 0.90f * sel_pulse : 0.84f, 1.0f);
            draw_text_row(snap.menu_row == 1 ? 4 : 5, r1_y, snap.menu_row == 1 ? 0.90f * sel_pulse : 0.84f, 1.0f);
            draw_text_row(snap.menu_row == 2 ? 6 : 7, r2_y, snap.menu_row == 2 ? 0.90f * sel_pulse : 0.84f, 1.0f);
        }

        // 6. HD Copyright Footer with ATLUS & RED COMPANY badges
        if (snap.show_copyright || snap.show_press_start || snap.show_menu) {
            draw_text_row(8, static_cast<float>(height) - 32.0f * unit, 0.84f, 1.0f);
        }
    }

    // =========================================================================
    // PATH C: HD IN-GAME HUD (Toasts #7, Intimacy #6, Minimap #9, Banners #2, Portraits #1)
    // =========================================================================
    if (draw_hud) {
        if (!g_res.mc_panel_prompt.tried) {
            fs::path dir = find_hd_assets_dir();
            if (!dir.empty()) {
                load_png_texture(dir / "mc_panel_prompt.png", g_res.mc_panel_prompt);
                load_png_texture(dir / "mc_panel_slot_sel.png", g_res.mc_panel_slot_sel);
            } else {
                g_res.mc_panel_prompt.tried = true;
            }
        }
        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_STENCIL_TEST);
        glEnable(GL_BLEND);
        g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        g_gl.UseProgram(g_res.prog);
        g_gl.Uniform1i(g_res.u_tex, 0);
        g_gl.BindVertexArray(g_res.vao);

        const float unit = std::min(static_cast<float>(height) / 720.0f,
                                    static_cast<float>(width) / 1280.0f);
        char lbuf[32] = {};
        text_xlate_get_language(lbuf, sizeof(lbuf));
        const std::string cur_lang = sanitize_lang_code(lbuf);

        // 1. HD Toast Notification (Top-Center: Quick Save / Auto-Save / Battle Speed / No Encounters)
        if (toast.active && toast.alpha > 0.01f) {
            const float tw = 520.0f * unit;
            const float th = 52.0f * unit;
            const float tx = (static_cast<float>(width) - tw) * 0.5f;
            const float ty = 18.0f * unit;
            if (g_res.mc_panel_prompt.id) {
                draw_quad_px(width, height, tx, ty, tw, th,
                             0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_prompt.id,
                             1.0f, 1.0f, 1.0f, 0.92f * toast.alpha);
            }
            const CachedTex* tt = get_or_render_hd_text(
                toast.text, 560, 56, 24, 248, 244, 220, true, cur_lang);
            if (tt && tt->id) {
                draw_quad_px(width, height, tx + 10.0f * unit, ty + 4.0f * unit,
                             tw - 20.0f * unit, th - 8.0f * unit,
                             0.0f, 0.0f, 1.0f, 1.0f, tt->id,
                             1.0f, 1.0f, 1.0f, toast.alpha);
            }
        }

        // 2. Heroine Intimacy HUD Widget (#6, Top-Right, toggled with F3 or auto-shown on date delta)
        if (intimacy.visible && !draw_title && !draw_mc) {
            static const char* kGirlsEn[7] = {"Sodina", "Wyna", "Kyleen", "Nelsha", "Muza", "Marion", "Milene"};
            static const char* kGirlsRu[7] = {"Содина", "Вайна", "Кайлин", "Нельша", "Муза", "Марион", "Милена"};
            static const char* kGirlsUk[7] = {"Содіна", "Вайна", "Кайлін", "Нельша", "Муза", "Маріон", "Мілена"};
            const char** names = (cur_lang == "ru") ? kGirlsRu : ((cur_lang == "uk") ? kGirlsUk : kGirlsEn);

            std::string body = (cur_lang == "ru") ? "Близость [F3]\n" :
                               (cur_lang == "uk") ? "Близькість [F3]\n" : "Intimacy [F3]\n";
            int shown = 0;
            for (int g = 0; g < 7; ++g) {
                if (intimacy.levels[g] > 0 || intimacy.last_changed_idx == g) {
                    char row[64];
                    if (intimacy.last_changed_idx == g && intimacy.last_delta != 0) {
                        std::snprintf(row, sizeof(row), "%s: Lv.%u (%+d!)\n",
                                      names[g], intimacy.levels[g], intimacy.last_delta);
                    } else {
                        std::snprintf(row, sizeof(row), "%s: Lv.%u\n", names[g], intimacy.levels[g]);
                    }
                    body += row;
                    ++shown;
                }
            }
            if (shown == 0) body += (cur_lang == "ru") ? "Пока нет встреч" : "No heroines met";

            const float pw = 248.0f * unit;
            const float ph = (52.0f + std::max(1, shown) * 26.0f) * unit;
            const float px = static_cast<float>(width) - pw - 16.0f * unit;
            const float py = 16.0f * unit;
            if (g_res.mc_panel_slot_sel.id) {
                draw_quad_px(width, height, px, py, pw, ph,
                             0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_slot_sel.id,
                             1.0f, 1.0f, 1.0f, 0.86f);
            }
            const CachedTex* it = get_or_render_hd_text(
                body, 280, static_cast<int>(52 + std::max(1, shown) * 28), 20,
                255, 224, 232, false, cur_lang);
            if (it && it->id) {
                draw_quad_px(width, height, px + 10.0f * unit, py + 6.0f * unit,
                             pw - 20.0f * unit, ph - 12.0f * unit,
                             0.0f, 0.0f, 1.0f, 1.0f, it->id,
                             1.0f, 1.0f, 1.0f, 0.96f);
            }
        }

        // 3. Smart HD Minimap & Compass (#9, Bottom-Right, toggled with F2)
        if (minimap.visible && !draw_title && !draw_mc) {
            const float mw = 216.0f * unit;
            const float mh = 112.0f * unit;
            const float mx = static_cast<float>(width) - mw - 16.0f * unit;
            const float my = static_cast<float>(height) - mh - 16.0f * unit;
            if (g_res.mc_panel_slot_sel.id) {
                draw_quad_px(width, height, mx, my, mw, mh,
                             0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_slot_sel.id,
                             1.0f, 1.0f, 1.0f, 0.84f);
            }
            // Compute cardinal heading from camera yaw
            static const char* kDir[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            float deg = minimap.cam_yaw_rad * (180.0f / 3.14159265f);
            while (deg < 0.0f) deg += 360.0f;
            while (deg >= 360.0f) deg -= 360.0f;
            const int dir_idx = static_cast<int>((deg + 22.5f) / 45.0f) & 7;
            // Quantize coords to multiples of 8 & heading to multiples of 10 deg so GDI text cache stays tiny!
            const int qdeg = (static_cast<int>(deg + 5.0f) / 10) * 10;
            const int qx   = (static_cast<int>(minimap.player_x) / 8) * 8;
            const int qz   = (static_cast<int>(minimap.player_z) / 8) * 8;
            char mbuf[128];
            if (cur_lang == "ru") {
                std::snprintf(mbuf, sizeof(mbuf), "Компас: %s (%d°)\nГлава %u · %s\nX:%d  Z:%d",
                              kDir[dir_idx], qdeg, minimap.chapter,
                              minimap.in_worldmap ? "Карта мира" : "Локация",
                              qx, qz);
            } else {
                std::snprintf(mbuf, sizeof(mbuf), "Compass: %s (%d°)\nCh.%u · %s\nX:%d  Z:%d",
                              kDir[dir_idx], qdeg, minimap.chapter,
                              minimap.in_worldmap ? "World Map" : "Field",
                              qx, qz);
            }
            const CachedTex* mt = get_or_render_hd_text(mbuf, 250, 118, 19, 196, 232, 255, true, cur_lang);
            if (mt && mt->id) {
                draw_quad_px(width, height, mx + 8.0f * unit, my + 6.0f * unit,
                             mw - 16.0f * unit, mh - 12.0f * unit,
                             0.0f, 0.0f, 1.0f, 1.0f, mt->id,
                             1.0f, 1.0f, 1.0f, 0.96f);
            }
        }

        // 4. HD Character Portrait Overlay (#1: 1998 cel-shaded anime HD portraits)
        if (portrait_snap.active && !draw_title && !draw_mc && !portrait_snap.char_id.empty()) {
            auto& ptex = g_portrait_cache[portrait_snap.char_id];
            if (!ptex.tried) {
                fs::path dir = find_hd_assets_dir();
                if (!dir.empty()) {
                    fs::path ppath = dir.parent_path() / "portraits_hd" / (portrait_snap.char_id + ".png");
                    if (!fs::exists(ppath)) {
                        ppath = dir / "portraits_hd" / (portrait_snap.char_id + ".png");
                    }
                    load_png_texture(ppath, ptex);
                } else {
                    ptex.tried = true;
                }
            }
            if (ptex.id) {
                float palpha = 1.0f;
                const float elapsed = static_cast<float>(t_now - portrait_snap.start_ms) * 0.001f;
                palpha = std::clamp(elapsed / 0.22f, 0.0f, 1.0f);
                if (portrait_snap.end_ms > 0 && t_now + 280u > portrait_snap.end_ms) {
                    const float rem = static_cast<float>(portrait_snap.end_ms - t_now) / 280.0f;
                    palpha = std::min(palpha, std::clamp(rem, 0.0f, 1.0f));
                }
                const float ph = 256.0f * unit;
                const float pw = ph * (static_cast<float>(ptex.w) / std::max(1.0f, static_cast<float>(ptex.h)));
                const float px = 22.0f * unit;
                const float py = static_cast<float>(height) - ph - 180.0f * unit;
                if (g_res.mc_panel_slot_sel.id) {
                    draw_quad_px(width, height, px - 10.0f * unit, py - 10.0f * unit,
                                 pw + 20.0f * unit, ph + 20.0f * unit,
                                 0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_slot_sel.id,
                                 1.0f, 1.0f, 1.0f, 0.72f * palpha);
                }
                draw_quad_px(width, height, px, py, pw, ph,
                             0.0f, 0.0f, 1.0f, 1.0f, ptex.id,
                             1.0f, 1.0f, 1.0f, palpha);
            }
        }

        // 5. HD Overlay Banners (#2: GAME OVER, Chapter Cards, PAUSE, Now Loading)
        if (banner_snap.active && !draw_title && !draw_mc) {
            float balpha = 1.0f;
            const float elapsed = static_cast<float>(t_now - banner_snap.start_ms) * 0.001f;
            balpha = std::clamp(elapsed / 0.28f, 0.0f, 1.0f);
            if (banner_snap.end_ms > 0 && t_now + 350u > banner_snap.end_ms) {
                const float rem = static_cast<float>(banner_snap.end_ms - t_now) / 350.0f;
                balpha = std::min(balpha, std::clamp(rem, 0.0f, 1.0f));
            }

            std::string title_str;
            uint8_t tr = 255, tg = 240, tb = 190;
            if (banner_snap.kind == HdBannerKind::GameOver) {
                title_str = (cur_lang == "ru") ? "КОНЕЦ ИГРЫ" :
                            (cur_lang == "uk") ? "КІНЕЦЬ ГРИ" : "GAME OVER";
                tr = 255; tg = 120; tb = 120;
            } else if (banner_snap.kind == HdBannerKind::ChapterCard) {
                title_str = banner_snap.subtitle.empty() ? "NEW CHAPTER" : banner_snap.subtitle;
                tr = 255; tg = 228; tb = 152;
            } else if (banner_snap.kind == HdBannerKind::Paused) {
                title_str = (cur_lang == "ru") ? "ПАУЗА" :
                            (cur_lang == "uk") ? "ПАУЗА" : "PAUSED";
                tr = 220; tg = 238; tb = 255;
            } else if (banner_snap.kind == HdBannerKind::NowLoading) {
                title_str = (cur_lang == "ru") ? "ЗАГРУЗКА..." :
                            (cur_lang == "uk") ? "ЗАВАНТАЖЕННЯ..." : "NOW LOADING...";
                tr = 210; tg = 232; tb = 255;
            }

            if (!title_str.empty()) {
                const bool compact = (banner_snap.kind == HdBannerKind::NowLoading);
                const float bw = (compact ? 320.0f : 620.0f) * unit;
                const float bh = (compact ? 58.0f : 124.0f) * unit;
                const float bx = compact ? (static_cast<float>(width) - bw - 22.0f * unit)
                                         : (static_cast<float>(width) - bw) * 0.5f;
                const float by = compact ? (static_cast<float>(height) - bh - 22.0f * unit)
                                         : (static_cast<float>(height) - bh) * 0.42f;
                if (g_res.mc_panel_prompt.id) {
                    draw_quad_px(width, height, bx, by, bw, bh,
                                 0.0f, 0.0f, 1.0f, 1.0f, g_res.mc_panel_prompt.id,
                                 1.0f, 1.0f, 1.0f, 0.92f * balpha);
                }
                const CachedTex* bt = get_or_render_hd_text(
                    title_str, compact ? 340 : 680, compact ? 64 : 116,
                    compact ? 24 : 44, tr, tg, tb, true, cur_lang);
                if (bt && bt->id) {
                    draw_quad_px(width, height, bx + 14.0f * unit, by + 8.0f * unit,
                                 bw - 28.0f * unit, bh - 16.0f * unit,
                                 0.0f, 0.0f, 1.0f, 1.0f, bt->id,
                                 1.0f, 1.0f, 1.0f, balpha);
                }
            }
        }
    }

    // Restore exact previous GL state
    glPixelStorei(GL_UNPACK_ALIGNMENT, prev_unpack_align);
    g_gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prev_tex0));
    g_gl.ActiveTexture(static_cast<GLenum>(prev_active_tex));
    g_gl.BindVertexArray(static_cast<GLuint>(prev_vao));
    g_gl.BindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prev_vbo));
    g_gl.UseProgram(static_cast<GLuint>(prev_prog));
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    g_gl.BlendFuncSeparate(static_cast<GLenum>(prev_blend_src_rgb),
                           static_cast<GLenum>(prev_blend_dst_rgb),
                           static_cast<GLenum>(prev_blend_src_a),
                           static_cast<GLenum>(prev_blend_dst_a));
    if (prev_blend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
    if (prev_depth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
    if (prev_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (prev_cull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
    if (prev_stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
#endif
}

} // namespace

void hd_title_ensure_registered() {
    psx_host_set_hud_draw_cb(hd_title_gl_draw, nullptr);
}

void hd_memcard_set_active(bool active) {
    if (active) hd_title_ensure_registered();
    {
        std::lock_guard<std::mutex> lk(g_state_mtx);
        const uint64_t t = now_ms();
        if (active && !g_mc.active) {
            g_mc.first_active_ms = t;
        }
        g_mc.active = active;
        if (active) {
            g_mc.last_update_ms = t;
        }
    }
    g_mc_active.store(active, std::memory_order_relaxed);
}

void hd_memcard_update_prompt(const char* raw_en, const char* localized_utf8, const char* lang_code) {
    if (!raw_en) return;
    hd_title_ensure_registered();
    std::lock_guard<std::mutex> lk(g_state_mtx);
    const uint64_t t = now_ms();
    if (!g_mc.active) {
        g_mc.first_active_ms = t;
    }
    g_mc.active = true;
    g_mc.last_update_ms = t;
    if (lang_code && lang_code[0]) {
        std::snprintf(g_mc.lang, sizeof(g_mc.lang), "%s", lang_code);
    }

    // Clean display string (strip control tags like \r, collapse extra whitespace)
    std::string disp = (localized_utf8 && localized_utf8[0]) ? std::string(localized_utf8) : std::string(raw_en);
    std::string clean;
    clean.reserve(disp.size());
    for (char c : disp) {
        if (c == '\r') continue;
        clean.push_back(c);
    }
    g_mc.prompt_utf8 = std::move(clean);

    // Infer exact phase & selected slot from the canonical English PS1 string
    if (std::strstr(raw_en, "CHECKING MEMORY CARD") != nullptr) {
        g_mc.phase = McPhase::Checking;
        if (std::strstr(raw_en, "SLOT 2") != nullptr) g_mc.selected_slot = 1;
        else if (std::strstr(raw_en, "SLOT 1") != nullptr) g_mc.selected_slot = 0;
    } else if (std::strstr(raw_en, "SLOT 2") != nullptr &&
               std::strstr(raw_en, "FILE") == nullptr &&
               std::strstr(raw_en, "LOAD") == nullptr &&
               std::strstr(raw_en, "SAVE") == nullptr) {
        g_mc.phase = McPhase::SlotSelect;
        g_mc.selected_slot = 1;
    } else if (std::strstr(raw_en, "SLOT 1") != nullptr &&
               std::strstr(raw_en, "FILE") == nullptr &&
               std::strstr(raw_en, "LOAD") == nullptr &&
               std::strstr(raw_en, "SAVE") == nullptr) {
        g_mc.phase = McPhase::SlotSelect;
        g_mc.selected_slot = 0;
    } else if (std::strstr(raw_en, "LOAD THIS") != nullptr ||
               std::strstr(raw_en, "OVERWRITE") != nullptr ||
               std::strstr(raw_en, "FORMAT") != nullptr) {
        g_mc.phase = McPhase::Confirm;
    } else if (std::strstr(raw_en, "FILE") != nullptr ||
               std::strstr(raw_en, "LOAD") != nullptr ||
               std::strstr(raw_en, "SAVE") != nullptr) {
        g_mc.phase = McPhase::FileSelect;
    }

    g_mc_active.store(true, std::memory_order_relaxed);
}

void hd_memcard_on_pad_pressed(uint16_t pressed_mask) {
    if (!g_mc_active.load(std::memory_order_relaxed) || pressed_mask == 0) return;
    std::lock_guard<std::mutex> lk(g_state_mtx);
    if (!g_mc.active) return;
    if (g_mc.phase == McPhase::SlotSelect) {
        if (pressed_mask & 0x0080u) g_mc.selected_slot = 0; // Left
        if (pressed_mask & 0x0020u) g_mc.selected_slot = 1; // Right
    } else if (g_mc.phase == McPhase::FileSelect) {
        if ((pressed_mask & 0x0010u) && g_mc.selected_file > 0) --g_mc.selected_file; // Up
        if ((pressed_mask & 0x0040u) && g_mc.selected_file < 2) ++g_mc.selected_file; // Down
        if (pressed_mask & 0x1000u) g_mc.phase = McPhase::SlotSelect; // Triangle = back to slot select
    } else if (g_mc.phase == McPhase::Confirm) {
        if (pressed_mask & 0x0010u) g_mc.confirm_yes = 1;
        if (pressed_mask & 0x0040u) g_mc.confirm_yes = 0;
        if (pressed_mask & 0x1000u) g_mc.phase = McPhase::FileSelect;
    }
}

void hd_title_begin_frame(int32_t title_state, int16_t logo_dy, int32_t fade_s5, const char* lang_code) {
    hd_title_ensure_registered();
    g_mc_active.store(false, std::memory_order_relaxed);
    const uint64_t t = now_ms();
    float fade = 1.0f;
    if (fade_s5 >= 0 && fade_s5 <= 32) {
        fade = static_cast<float>(fade_s5) / 32.0f;
    }
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_mc.active = false;
    // Commit the PREVIOUS completed frame (after all its mark_menu/mark_press_start/mark_copyright
    // calls have finished!) — never commit a half-built frame on VBlank!
    if (g_has_pending) {
        // Preserve menu/press_start if this single frame had neither (prevents 1-frame menu blink)
        if (!g_pending.show_menu && !g_pending.show_press_start && g_live.active &&
            g_pending.title_state == g_live.title_state) {
            g_pending.show_menu = g_live.show_menu;
            g_pending.menu_row = g_live.menu_row;
            g_pending.show_press_start = g_live.show_press_start;
            g_pending.show_copyright = g_live.show_copyright;
        }
        g_live = g_pending;
        g_live.last_update_ms = t;
    } else if (!g_live.active) {
        g_pending.first_active_ms = t;
        g_live.first_active_ms = t;
    }
    if (!g_live.active) {
        g_pending.first_active_ms = t;
    } else {
        g_pending.first_active_ms = g_live.first_active_ms;
    }
    g_pending.active = true;
    g_pending.title_state = title_state;
    g_pending.logo_dy = logo_dy;
    g_pending.fade_alpha = fade;
    g_pending.show_press_start = false;
    g_pending.show_menu = false;
    g_pending.show_copyright = false;
    g_pending.last_update_ms = t;
    if (lang_code && lang_code[0]) {
        std::snprintf(g_pending.lang, sizeof(g_pending.lang), "%s", lang_code);
    }
    g_has_pending = true;
    if (!g_live.active) {
        g_live = g_pending;
    }
    g_idle_vblanks.store(0, std::memory_order_relaxed);
    g_is_active.store(true, std::memory_order_relaxed);
}

void hd_title_mark_press_start() {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_pending.show_press_start = true;
    g_pending.last_update_ms = now_ms();
    if (g_live.active && !g_live.show_menu) {
        g_live.show_press_start = true;
        g_live.last_update_ms = g_pending.last_update_ms;
    }
}

void hd_title_mark_menu(int menu_row) {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_pending.show_menu = true;
    g_pending.menu_row = std::clamp(menu_row, 0, 2);
    g_pending.last_update_ms = now_ms();
    if (g_live.active) {
        g_live.show_menu = true;
        g_live.menu_row = g_pending.menu_row;
        g_live.last_update_ms = g_pending.last_update_ms;
    }
}

void hd_title_mark_copyright() {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_pending.show_copyright = true;
    g_pending.last_update_ms = now_ms();
    if (g_live.active) {
        g_live.show_copyright = true;
        g_live.last_update_ms = g_pending.last_update_ms;
    }
}

void hd_title_vblank_tick() {
    if (!g_is_active.load(std::memory_order_relaxed)) return;
    // Allow up to 6 VBlanks (100ms) between 30fps Title Screen frames before
    // deactivating HD Title, and NEVER overwrite g_live with a half-built g_pending!
    if (g_idle_vblanks.fetch_add(1, std::memory_order_relaxed) >= 6) {
        std::lock_guard<std::mutex> lk(g_state_mtx);
        g_live.active = false;
        g_pending.active = false;
        g_has_pending = false;
        g_is_active.store(false, std::memory_order_relaxed);
    }
}

void hd_banner_trigger(HdBannerKind kind, const char* subtitle_utf8, int duration_ms) {
    hd_title_ensure_registered();
    std::lock_guard<std::mutex> lk(g_state_mtx);
    const uint64_t t = now_ms();
    g_banner.active = (kind != HdBannerKind::None);
    g_banner.kind = kind;
    g_banner.subtitle = (subtitle_utf8 && subtitle_utf8[0]) ? subtitle_utf8 : "";
    g_banner.start_ms = t;
    g_banner.end_ms = (duration_ms > 0) ? (t + static_cast<uint64_t>(duration_ms)) : 0u;
    g_overlay_active.store(g_banner.active || g_portrait.active, std::memory_order_relaxed);
}

void hd_banner_clear() {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_banner.active = false;
    g_banner.kind = HdBannerKind::None;
    g_banner.subtitle.clear();
    g_overlay_active.store(g_portrait.active, std::memory_order_relaxed);
}

void hd_portrait_show(const char* char_id, int duration_ms) {
    if (!char_id || !char_id[0]) return;
    hd_title_ensure_registered();
    std::lock_guard<std::mutex> lk(g_state_mtx);
    const uint64_t t = now_ms();
    g_portrait.active = true;
    g_portrait.char_id = char_id;
    g_portrait.start_ms = t;
    g_portrait.end_ms = (duration_ms > 0) ? (t + static_cast<uint64_t>(duration_ms)) : 0u;
    g_overlay_active.store(true, std::memory_order_relaxed);
}

void hd_portrait_clear() {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_portrait.active = false;
    g_portrait.char_id.clear();
    g_overlay_active.store(g_banner.active, std::memory_order_relaxed);
}

bool hd_title_is_active() {
    return g_is_active.load(std::memory_order_relaxed) ||
           g_mc_active.load(std::memory_order_relaxed);
}

void hd_title_session_reset() {
    std::lock_guard<std::mutex> lk(g_state_mtx);
    g_live.active = false;
    g_pending.active = false;
    g_has_pending = false;
    g_mc.active = false;
    g_mc.prompt_utf8.clear();
    g_mc.selected_slot = 0;
    g_mc.selected_file = 0;
    g_mc.phase = McPhase::Checking;
    g_banner.active = false;
    g_banner.subtitle.clear();
    g_portrait.active = false;
    g_portrait.char_id.clear();
    g_is_active.store(false, std::memory_order_relaxed);
    g_mc_active.store(false, std::memory_order_relaxed);
    g_overlay_active.store(false, std::memory_order_relaxed);
    g_idle_vblanks.store(0, std::memory_order_relaxed);
}

} // namespace tapc
