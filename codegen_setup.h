#pragma once

struct RecompLauncherCGameInfo;

#ifdef __cplusplus
extern "C" {
#endif

void psx_game_codegen_setup_apply(struct RecompLauncherCGameInfo* gi);
void psx_game_codegen_relaunch_or_exit(const char* disc_path);
void psx_game_codegen_forward_if_built(int argc, char** argv);

#ifdef __cplusplus
}
#endif
