#pragma once

#include <cstdint>

namespace tapc {

enum class McPhase : int {
    Checking = 0,
    SlotSelect = 1,
    FileSelect = 2,
    Confirm = 3,
};

// Ensures the OpenGL HUD callback is registered with the psxrecomp runtime.
// Safe to call repeatedly (idempotent; re-registers if cleared on GL restart).
void hd_title_ensure_registered();

// Called from override_title_draw_anim when TitleMain renders a Title Screen frame.
void hd_title_begin_frame(int32_t title_state, int16_t logo_dy, int32_t fade_s5, const char* lang_code);
void hd_title_mark_press_start();
void hd_title_mark_menu(int menu_row);
void hd_title_mark_copyright();

enum class HdBannerKind : int {
    None        = 0,
    GameOver    = 1,
    ChapterCard = 2,
    Paused      = 3,
    NowLoading  = 4,
};

// Called when entering or interacting with the Memory Card / Save & Load screen.
void hd_memcard_set_active(bool active);
void hd_memcard_update_prompt(const char* raw_en, const char* localized_utf8, const char* lang_code);
void hd_memcard_on_pad_pressed(uint16_t pressed_mask);

// #2: Trigger an HD stylized overlay banner (GAME OVER, Chapter Card, PAUSE, Now Loading).
void hd_banner_trigger(HdBannerKind kind, const char* subtitle_utf8, int duration_ms);
void hd_banner_clear();

// #1: Show an authentic 1998 anime HD character portrait overlay (e.g. "sodina", "wyna", "meis").
void hd_portrait_show(const char* char_id, int duration_ms);
void hd_portrait_clear();

// Called once per VBlank tick so the HD title automatically deactivates the
// instant TitleMain stops drawing (New Game, Load Game, FMV, Demo, etc.).
void hd_title_vblank_tick();

// Called on session reset / game restart.
void hd_title_session_reset();

// Lock-free check whether HD Title Screen or HD Memory Card UI is currently active.
bool hd_title_is_active();

} // namespace tapc
