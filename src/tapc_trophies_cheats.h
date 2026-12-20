#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void tapc_trophies_cheats_reset(void);
void tapc_trophies_cheats_tick(void);
void tapc_trophies_on_game_string(const char* raw_en, unsigned long len);

int  tapc_trophies_count(void);
int  tapc_trophies_total_points(void);
int  tapc_trophies_unlocked_count(void);
int  tapc_trophies_unlocked_points(void);

void        tapc_trophies_set_active_memcard_path(const char* mcd_path);
const char* tapc_trophies_get_active_memcard_path(void);

int  tapc_trophy_get_info(int idx,
                          uint32_t* out_ra_id,
                          int* out_points,
                          const char** out_type,
                          const char** out_title,
                          const char** out_desc,
                          int* out_unlocked,
                          const char** out_unlock_date,
                          const char* lang);

void tapc_trophy_set_unlocked(int idx, int unlocked);
void tapc_trophies_unlock_all(int unlocked);

// Helpers used by RetroAchievements sync & offline-to-RA migration
int  tapc_trophies_merge_from_ra(uint32_t ra_id, const char* date_str);
int  tapc_trophies_collect_unlocked_ra_ids(uint32_t* out_ids, int max_ids);
int  tapc_trophies_import_legacy_files(void);
int  tapc_cheats_any_enabled(void);

int  tapc_cheats_count(void);
int  tapc_cheat_get_info(int idx,
                         const char** out_title,
                         const char** out_desc,
                         int* out_enabled,
                         const char* lang);
void tapc_cheat_set_enabled(int idx, int enabled);

#ifdef __cplusplus
}
#endif
