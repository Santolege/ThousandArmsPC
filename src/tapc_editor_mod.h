#ifndef TAPC_EDITOR_MOD_H
#define TAPC_EDITOR_MOD_H

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize and load mods/editor_project/ (if enabled in project.json). */
void tapc_editor_mod_init(void);

/* Reload mods/editor_project/ live from disk (hotkey Ctrl+F11). */
void tapc_editor_mod_reload(void);

/* Per-VBlank runtime tick: applies RAM character overrides and evaluates
 * custom Quests & Events created in Thousand Arms Studio. */
void tapc_editor_mod_vblank_tick(void);

#ifdef __cplusplus
}
#endif

#endif /* TAPC_EDITOR_MOD_H */
