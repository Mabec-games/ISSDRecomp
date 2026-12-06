/*
 * ISS Deluxe (SLES-00511): portable Windows build.
 *
 * Everything the game writes stays in the folder it was unzipped to: settings,
 * saves, mods and the overlay cache already live next to the executable. The
 * framework keeps four other stores in per-user folders on Windows; at startup
 * (before the launcher or runtime reads them) this points each one into the
 * game folder instead:
 *
 *   store                          default                                   here
 *   seamless resident cache        %LOCALAPPDATA%\<title>\seamless           cache\resident\<title>\seamless
 *   media import cache             %LOCALAPPDATA%\psxrecomp\imports          cache\localappdata\psxrecomp\imports
 *   Vulkan pipeline cache          %APPDATA%\retcomm\psxrecomp\...           cache\vulkan-pipelines
 *   launcher keyboard profiles     %APPDATA%\recomp-ui\keyboard-profiles\    keyboard-profiles\<id>
 *   overlay / BIOS build scratch   %TEMP%\psx_bios_module_* etc.             cache\tmp
 *
 * Each is an environment variable the framework already reads (the media cache
 * has no override of its own, so LOCALAPPDATA is set for this process only;
 * child processes such as the overlay compiler inherit it, which keeps their
 * output in the game folder too). The bundled toolchain's Python reads TMPDIR
 * before TEMP, so its work folders (removed when a build ends, but left behind
 * by a crash) stay here as well; the game's own TEMP is not changed. A variable
 * the player set before launch is left alone.
 *
 * Linux builds keep their own layout (the AppImage's data folder) and compile
 * this file to nothing.
 */
#ifdef _WIN32
#include "mod_plugins.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>

static void set_default(const wchar_t *name, const wchar_t *dir, const wchar_t *sub)
{
    if (_wgetenv(name) && *_wgetenv(name))
        return;
    wchar_t value[MAX_PATH * 2];
    if (_snwprintf(value, sizeof value / sizeof value[0], L"%ls%ls", dir, sub) < 0)
        return;
    value[sizeof value / sizeof value[0] - 1] = 0;
    _wputenv_s(name, value);
}

PSX_MOD_CONSTRUCTOR(issd_portable_paths)
{
    wchar_t dir[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(NULL, dir, (DWORD)(sizeof dir / sizeof dir[0]));
    if (n == 0 || n >= sizeof dir / sizeof dir[0])
        return; /* unknown location: keep the framework defaults */
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash)
        return;
    slash[1] = 0; /* "<game folder>\" */

    set_default(L"PSX_RESIDENT_CACHE", dir, L"cache\\resident");
    set_default(L"PSX_VK_PIPELINE_CACHE_DIR", dir, L"cache");
    set_default(L"RECOMP_UI_KEYBOARD_PROFILES_DIR", dir, L"keyboard-profiles");
    /* Python skips a TMPDIR that does not exist, so create it first. */
    if (!_wgetenv(L"TMPDIR") || !*_wgetenv(L"TMPDIR")) {
        wchar_t tmp[MAX_PATH * 2];
        if (_snwprintf(tmp, sizeof tmp / sizeof tmp[0], L"%lscache", dir) >= 0) {
            tmp[sizeof tmp / sizeof tmp[0] - 1] = 0;
            CreateDirectoryW(tmp, NULL);
            if (_snwprintf(tmp, sizeof tmp / sizeof tmp[0], L"%lscache\\tmp", dir) >= 0) {
                tmp[sizeof tmp / sizeof tmp[0] - 1] = 0;
                if (CreateDirectoryW(tmp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS)
                    _wputenv_s(L"TMPDIR", tmp);
            }
        }
    }
    /* Always: the player's real LOCALAPPDATA is exactly what must not be used. */
    wchar_t local[MAX_PATH * 2];
    if (_snwprintf(local, sizeof local / sizeof local[0], L"%lscache\\localappdata", dir) >= 0) {
        local[sizeof local / sizeof local[0] - 1] = 0;
        _wputenv_s(L"LOCALAPPDATA", local);
    }
}
#else
typedef int issd_portable_unused; /* not empty: ISO C needs one declaration */
#endif
