#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Current application version tag for GitHub release update check (#12)
#define TAPC_APP_VERSION_TAG "v2.0.0"

// Controller button prompt styles (#8)
typedef enum TapcPadStyle {
    TAPC_PAD_STYLE_PS       = 0, // PlayStation: Cross / Circle / Triangle / Square
    TAPC_PAD_STYLE_XBOX     = 1, // Xbox: A / B / Y / X
    TAPC_PAD_STYLE_NINTENDO = 2, // Nintendo: B / A / X / Y
    TAPC_PAD_STYLE_KEYBOARD = 3, // Keyboard: Z / X / C / V
} TapcPadStyle;

// Lifecycle
void tapc_qol_init(void);
void tapc_qol_reset(void);
void tapc_qol_tick(void);

// Lock-free fast check for OpenGL HUD callback (0 = nothing to draw -> instant return)
int  tapc_qol_hud_any_active(void);

// Safe main-thread-only SDL3 gamepad type detection (never call from CPU thread!)
void tapc_qol_poll_gamepad_main_thread(void);

// Auto-detect discrete GPU (returns 1 for NVIDIA/AMD RX/Intel Arc -> 4x, 0 for integrated GPU -> 2x)
int  tapc_qol_detect_discrete_gpu(void);
int  tapc_qol_is_gl_renderer_discrete(const char* gl_renderer);

// Battery / Low-Power Performance Mode (Launcher checkbox: disables PGXP & Rewind, clamps to 2x)
int  tapc_qol_get_battery_mode(void);
void tapc_qol_set_battery_mode(int enabled);

// #12: Asynchronous non-blocking GitHub Releases update check for the Launcher
// Returns 1 if a newer release is available, 0 otherwise.
int tapc_qol_check_update_status(char* out_tag, int tag_cap, char* out_url, int url_cap);

// #5: Battle Turbo (1x / 2x / 3x) & No Random Encounters
int  tapc_qol_get_speed_multiplier(void);
void tapc_qol_cycle_speed(void);
int  tapc_qol_get_no_encounters(void);
void tapc_qol_toggle_no_encounters(void);

// #7: Conflict-free Auto-Save & native Quick Save / Quick Load HD toast notifications
int  tapc_qol_get_autosave_enabled(void);
void tapc_qol_toggle_autosave(void);
void tapc_qol_notify_savestate(int slot, int is_save, int ok);

// #6: Girl Intimacy HUD widget (F3)
int  tapc_qol_get_intimacy_hud(void);
void tapc_qol_toggle_intimacy_hud(void);

// #9: Smart HD Minimap & Compass (F2)
int  tapc_qol_get_minimap_enabled(void);
void tapc_qol_toggle_minimap(void);

// #3: Smooth 60 FPS Camera Interpolation toggle (F9 or Shift+F4)
int  tapc_qol_get_smooth_cam(void);
void tapc_qol_toggle_smooth_cam(void);

// #8: Active controller button icon style (auto-detected via SDL3, or cycled via Shift+F8)
int  tapc_qol_get_pad_style(void);
void tapc_qol_cycle_pad_style(void);

// Snapshot structs consumed by OpenGL HD HUD renderer (tapc_hd_title.cpp)
typedef struct TapcHudToast {
    int  active;
    char text[192];
    float alpha;
} TapcHudToast;

typedef struct TapcIntimacySnapshot {
    int     visible;
    uint8_t levels[7];       // 0..10 for Sodina, Wyna, Kyleen, Nelsha, Muza, Marion, Milene
    int     last_changed_idx; // -1 if none recently
    int     last_delta;       // +1 / -1
    float   delta_alpha;      // fades out over 3.5s
} TapcIntimacySnapshot;

typedef struct TapcMinimapSnapshot {
    int   visible;
    uint8_t chapter;
    float cam_yaw_rad;
    float player_x;
    float player_z;
    int   in_worldmap;
} TapcMinimapSnapshot;

void tapc_qol_get_toast(TapcHudToast* out);
void tapc_qol_get_intimacy(TapcIntimacySnapshot* out);
void tapc_qol_get_minimap(TapcMinimapSnapshot* out);

// Push a custom HD HUD toast message (UTF-8)
void tapc_qol_push_toast(const char* utf8_msg, int duration_ms);

#ifdef __cplusplus
}
#endif
