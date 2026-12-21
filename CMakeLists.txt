cmake_minimum_required(VERSION 3.20)

set(PSXRECOMP_ROOT "C:/Users/santo/.gemini/antigravity/scratch/thousand-arms-recomp/psxrecomp-src" CACHE PATH "Path to psxrecomp" FORCE)
set(RECOMP_UI_ROOT "C:/Users/santo/.gemini/antigravity/scratch/thousand-arms-recomp/recomp-ui-src" CACHE PATH "Path to recomp-ui" FORCE)

project(ThousandArmsPC LANGUAGES C CXX)

set(PSX_SETUP_WIZARD ON CACHE BOOL "Advertise setup wizard in recomp-ui" FORCE)
set(PSX_PGXP_DEMAND_REGIONS ON CACHE BOOL "Compile reconstructible integer precision at observation boundaries" FORCE)
include("${PSXRECOMP_ROOT}/runtime/runtime.cmake")

set(PSX_PRELOADED_MODS "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded")
if(NOT IS_DIRECTORY "${PSX_PRELOADED_MODS}")
    set(PSX_PRELOADED_MODS "NONE")
endif()

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_SETUP_WIZARD
    PGXP
    WINDOW_TITLE "Thousand Arms PC"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 1
    LAUNCHER_BOXART "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/boxart.tga"
    LAUNCHER_BRAND "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/brand.tga"
    APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/psxrecomp.ico"
    GEN_MARKER "${CMAKE_CURRENT_SOURCE_DIR}/generated/SLUS_008.45_dispatch.c"
    GEN_FULL_GLOB "${CMAKE_CURRENT_SOURCE_DIR}/generated/SLUS_008.45_full_*.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
    EXTRAS_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_plugin.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_trophies_cheats.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_undub.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_freecam.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_editor_mod.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_ra.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_hd_title.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_qol.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tapc_hd_fmv.cpp"
)

set_target_properties(psx-runtime PROPERTIES OUTPUT_NAME "Thousand Arms PC")
target_include_directories(psx-runtime PRIVATE "${PSXRECOMP_ROOT}/runtime/third_party")
if(WIN32)
    target_link_libraries(psx-runtime PRIVATE winhttp gdi32)
endif()
if(NOT MSVC)
    set_source_files_properties(
        "${PSXRECOMP_ROOT}/recompiler/src/config_loader.cpp"
        "${PSXRECOMP_ROOT}/recompiler/src/ps1_exe_parser.cpp"
        PROPERTIES COMPILE_DEFINITIONS "FMT_CONSTEVAL="
    )
endif()

if(WIN32 AND CMAKE_RC_COMPILER)
    set(_tapc_ver_rc "${CMAKE_CURRENT_BINARY_DIR}/tapc_version.rc")
    file(WRITE "${_tapc_ver_rc}"
"1 VERSIONINFO
FILEVERSION 1,0,0,0
PRODUCTVERSION 1,0,0,0
BEGIN
    BLOCK \"StringFileInfo\"
    BEGIN
        BLOCK \"040904B0\"
        BEGIN
            VALUE \"CompanyName\", \"Thousand Arms PC Recomp\\0\"
            VALUE \"FileDescription\", \"Thousand Arms PC\\0\"
            VALUE \"FileVersion\", \"1.0.0\\0\"
            VALUE \"InternalName\", \"Thousand Arms PC\\0\"
            VALUE \"OriginalFilename\", \"Thousand Arms PC.exe\\0\"
            VALUE \"ProductName\", \"Thousand Arms PC\\0\"
            VALUE \"ProductVersion\", \"1.0.0\\0\"
        END
    END
    BLOCK \"VarFileInfo\"
    BEGIN
        VALUE \"Translation\", 0x0409, 1200
    END
END
")
    add_library(tapc_version_res OBJECT "${_tapc_ver_rc}")
    target_sources(psx-runtime PRIVATE $<TARGET_OBJECTS:tapc_version_res>)
endif()

foreach(_PSX_RUNTIME_CONFIG game.toml game_options.toml disc_set.json catalog_identity.json ThousandArmsPC_Translation_RU_UK.psxmod)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}")
        add_custom_command(TARGET psx-runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}"
                "$<TARGET_FILE_DIR:psx-runtime>/${_PSX_RUNTIME_CONFIG}"
            COMMENT "Staging ${_PSX_RUNTIME_CONFIG}"
            VERBATIM)
    endif()
endforeach()

foreach(_TAPC_STAGE_DIR translations shaders tools exported_text assets movies_hd)
    if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${_TAPC_STAGE_DIR}")
        add_custom_command(TARGET psx-runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/${_TAPC_STAGE_DIR}"
                "$<TARGET_FILE_DIR:psx-runtime>/${_TAPC_STAGE_DIR}"
            COMMENT "Staging ${_TAPC_STAGE_DIR}"
            VERBATIM)
    endif()
endforeach()
