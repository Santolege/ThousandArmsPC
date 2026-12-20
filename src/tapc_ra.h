#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// RetroAchievements connection / sync state
enum TapcRaState {
    TAPC_RA_OFFLINE = 0,
    TAPC_RA_SYNCING = 1,
    TAPC_RA_CONNECTED = 2,
    TAPC_RA_ERROR = 3,
};

// Initialize RA client (loads ra_config.toml and auto-connects if a saved token exists).
void tapc_ra_init(void);

// Cleanly shut down background worker thread.
void tapc_ra_shutdown(void);

// Start async login with username + password, start session for game #11372,
// merge cloud unlocks into local saves/trophies.json, and migrate any offline
// local unlocks to the RetroAchievements account.
void tapc_ra_login(const char* username, const char* password, int hardcore);

// Sign out and clear saved token (local offline trophies remain untouched).
void tapc_ra_logout(void);

// Trigger an immediate two-way sync (cloud -> local + offline -> cloud migration).
void tapc_ra_sync_now(void);

// Toggle hardcore mode (persisted to ra_config.toml; ignored/forced softcore if cheats are enabled).
void tapc_ra_set_hardcore(int hardcore);

// Queue a newly unlocked in-game achievement for immediate RA submission.
void tapc_ra_notify_unlock(uint32_t ra_id);

// Periodic heartbeat tick (safe to call from VBlank; sends RA ping every ~2 minutes).
void tapc_ra_tick(void);

// Query current RA status for the Launcher UI (thread-safe).
void tapc_ra_get_status(int* out_state,
                        char* out_user, int user_cap,
                        int* out_score,
                        int* out_softcore_score,
                        int* out_hardcore,
                        int* out_migrated,
                        int* out_pending,
                        char* out_msg, int msg_cap);

#ifdef __cplusplus
}
#endif
