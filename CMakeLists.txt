cmake_minimum_required(VERSION 3.20)

set(PSXRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp" CACHE PATH
    "Path to psxrecomp")
if(NOT EXISTS "${PSXRECOMP_ROOT}/runtime/runtime.cmake")
    message(FATAL_ERROR
        "PSXRecomp runtime is missing: ${PSXRECOMP_ROOT}/runtime/runtime.cmake\n"
        "Run: git submodule update --init --recursive")
endif()

project(ISSDRecomp LANGUAGES C CXX)

# Enable the launcher, setup wizard and online play for this two-player title.
if(EXISTS "${PSXRECOMP_ROOT}/lib/recomp-net/CMakeLists.txt")
    set(PSX_NETPLAY ON CACHE BOOL "Enable launcher netplay" FORCE)
endif()
set(PSX_SETUP_WIZARD ON CACHE BOOL
    "Advertise first-run setup and Generate & rebuild" FORCE)
include("${PSXRECOMP_ROOT}/runtime/runtime.cmake")

set(PSX_PRELOADED_MODS "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded")
if(NOT IS_DIRECTORY "${PSX_PRELOADED_MODS}")
    set(PSX_PRELOADED_MODS "NONE")
endif()

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_NETPLAY_IF_PRESENT
    NETPLAY_LOBBY_URL "ws://netplay.retcomm.net:8765"
    ENABLE_SETUP_WIZARD
    WINDOW_TITLE "International Superstar Soccer Deluxe Recomp"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 2
    EXE_NAME "ISSDRecomp"
    LAUNCHER_BRAND "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/iss-deluxe-logo-alpha.tga"
    LAUNCHER_THEME "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/theme.ini"
    APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/issd-recomp.ico"
    GEN_MARKER "generated/SLES_005.11_dispatch.c"
    GEN_FULL_GLOB "generated/SLES_005.11_full_*.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
    EXTRAS_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/issd_widescreen.c"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/issd_netplay.c"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/issd_hud.c"
                   "${CMAKE_CURRENT_SOURCE_DIR}/src/issd_portable.c"
)
