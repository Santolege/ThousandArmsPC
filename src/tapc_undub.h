#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void tapc_undub_init(void);
int  tapc_voice_get_japanese(void);
void tapc_voice_set_japanese(int is_ja);
void tapc_voice_hint_us_disc_path(const char* path);
int  tapc_voice_jp_discs_available(void); /* bit 0 = JP Disc 1, bit 1 = JP Disc 2 */

#ifdef __cplusplus
}
#endif
