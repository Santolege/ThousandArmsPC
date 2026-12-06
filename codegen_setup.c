#include "codegen_setup.h"
#include "psxrecomp_codegen_host.h"

static const PsxrecompCodegenHostConfig kCodegenConfig = {
    .display_name = "Thousand Arms PC",
    .project_root_env = "THOUSAND_ARMS_PC_PROJECT_ROOT",
    .build_dir_env = "THOUSAND_ARMS_PC_BUILD_DIR",
    .force_setup_env = "THOUSAND_ARMS_PC_FORCE_SETUP",
    .psxrecomp_cli_relpath = "../thousand-arms-recomp/psxrecomp-src/psxrecomp_cli.py",
    .seed_cfg_relpath = "game.toml",
    .game_toml_relpath = "game.toml",
    .gen_marker_relpath = "generated/SLUS_008.45_dispatch.c",
    .build_dir_name = "build-release",
    .cmake_target = "psx-runtime",
    .exe_basename = "Thousand Arms PC",
    .prepare_note = "Thousand Arms PC native static recompilation.",
    .prepare_note_windows = "Thousand Arms PC native static recompilation for Windows 11 x64.",
    .prepare_note_no_cmake = "Thousand Arms PC native static recompilation.",
};

void psx_game_codegen_setup_apply(RecompLauncherCGameInfo* gi) {
    psxrecomp_codegen_host_apply(gi, &kCodegenConfig);
}

void psx_game_codegen_relaunch_or_exit(const char* disc_path) {
    psxrecomp_codegen_host_relaunch_or_exit(disc_path);
}

void psx_game_codegen_forward_if_built(int argc, char** argv) {
    psxrecomp_codegen_host_forward_if_built(&kCodegenConfig, argc, argv);
}
