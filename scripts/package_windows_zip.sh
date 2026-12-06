#!/usr/bin/env bash
# Cross-build the portable Windows x64 zip on Linux with MinGW-w64.
#
#   scripts/package_windows_zip.sh            # -> dist/ISSDRecomp-v<VERSION>-windows-x64.zip
#
# Needs: x86_64-w64-mingw32-gcc/g++ (GCC), cmake, ninja, python3, curl, and
# generated/ (the game's C code, made locally from your own disc; see README).
#
# The zip is self-contained: no installer, runtime or DLL beyond what ships
# with Windows 10/11. Everything the game writes stays in the unzipped folder
# (src/issd_portable.c). It holds:
#   ISSDRecomp.exe        game + launcher, SDL3/libstdc++/zlib linked in
#   assets/ bios/ mods/   launcher art, bundled OpenBIOS, mod packages
#   overlay_toolchain/    pinned Python + TinyCC + recompiler tools; turns a
#                         player's retail BIOS dump into a native module (the
#                         launcher offers the BIOS step only when it exists)
#   game.toml START_HERE.txt README.md licenses/
#
# Cache (ISSD_WIN_CACHE, default ~/.cache/issd-win): pinned downloads and the
# MinGW zlib build. Build trees: build-win/, build-win-recompiler/.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
VERSION="$(tr -d ' \r\n' < VERSION)"
CACHE="${ISSD_WIN_CACHE:-$HOME/.cache/issd-win}"
TOOLCHAIN="$ROOT/psxrecomp/cmake/toolchain-mingw-w64.cmake"
NAME="ISSDRecomp-v$VERSION-windows-x64"
STAGE="$ROOT/build-package/windows/$NAME"
JOBS="${JOBS:-$(nproc)}"

ZLIB_VERSION=1.3.1
ZLIB_URL="https://github.com/madler/zlib/releases/download/v$ZLIB_VERSION/zlib-$ZLIB_VERSION.tar.gz"
ZLIB_SHA256=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23

for tool in x86_64-w64-mingw32-gcc x86_64-w64-mingw32-g++ x86_64-w64-mingw32-strip cmake ninja python3 curl; do
    command -v "$tool" >/dev/null || { echo "missing required tool: $tool" >&2; exit 1; }
done
[[ -f generated/SLES_005.11_dispatch.c ]] || {
    echo "generated/ is missing: generate the game's C code from your disc first (README, Building from source)" >&2
    exit 1
}
mkdir -p "$CACHE" dist

# --- zlib for MinGW (recomp-persistence-core needs it) -----------------------
ZLIB_PREFIX="$CACHE/zlib-$ZLIB_VERSION-mingw"
if [[ ! -f "$ZLIB_PREFIX/lib/libz.a" ]]; then
    tarball="$CACHE/zlib-$ZLIB_VERSION.tar.gz"
    [[ -f "$tarball" ]] || curl -fL --retry 3 -o "$tarball" "$ZLIB_URL"
    echo "$ZLIB_SHA256  $tarball" | sha256sum -c --quiet - || {
        echo "zlib checksum mismatch; delete $tarball and retry" >&2; exit 1; }
    src="$CACHE/zlib-$ZLIB_VERSION"
    rm -rf "$src" && tar -xzf "$tarball" -C "$CACHE"
    make -C "$src" -f win32/Makefile.gcc PREFIX=x86_64-w64-mingw32- libz.a >/dev/null
    mkdir -p "$ZLIB_PREFIX/lib" "$ZLIB_PREFIX/include"
    cp "$src/libz.a" "$ZLIB_PREFIX/lib/"
    cp "$src/zlib.h" "$src/zconf.h" "$ZLIB_PREFIX/include/"
    cp "$src/LICENSE" "$ZLIB_PREFIX/LICENSE"
fi
ZLIB_ARGS=(-DZLIB_INCLUDE_DIR="$ZLIB_PREFIX/include" -DZLIB_LIBRARY="$ZLIB_PREFIX/lib/libz.a")

# --- the game (public channel, OpenBIOS) --------------------------------------
cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=Release -DPSX_DEBUG_TOOLS=OFF -DPSX_NATIVE_KERNEL=OFF \
    -DPSX_RELEASE_CHANNEL=public -DPSXRECOMP_BIOS_STEMS=OpenBIOS \
    -DPSX_GAME_VERSION="$VERSION" -DPSXRECOMP_ROOT="$ROOT/psxrecomp" \
    -DPSX_RUNTIME_IPO=OFF -DPSX_PGXP_VARIANT=OFF -DPSX_PYTHON=python3 \
    "${ZLIB_ARGS[@]}" >/dev/null
ninja -C build-win -j"$JOBS" psx-runtime

# --- recompiler tools for the overlay/BIOS toolchain (static, no DLLs) --------
cmake -S psxrecomp/recompiler -B build-win-recompiler -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXE_LINKER_FLAGS="-static -static-libgcc -static-libstdc++" \
    "${ZLIB_ARGS[@]}" >/dev/null
ninja -C build-win-recompiler -j"$JOBS" psxrecomp-game psxrecomp-bios

hash_of() { grep -o '0x[0-9a-fA-F]*' "$1" | head -1; }
game_hash="$(hash_of build-win/psxrecomp_codegen_include/overlay_codegen_hash.h)"
tool_hash="$(hash_of build-win-recompiler/runtime/include/overlay_codegen_hash.h)"
[[ -n "$game_hash" && "$game_hash" == "$tool_hash" ]] || {
    echo "codegen hash mismatch: game $game_hash, tools $tool_hash" >&2; exit 1; }

# --- stage ---------------------------------------------------------------------
rm -rf "$STAGE"
mkdir -p "$STAGE/licenses"
x86_64-w64-mingw32-strip --strip-debug -o "$STAGE/ISSDRecomp.exe" build-win/ISSDRecomp.exe
cp -r build-win/assets build-win/bios build-win/mods "$STAGE/"
cp game.toml README.md "$STAGE/"
cp recomp-ui/assets/common/fonts/NOTICE.md "$STAGE/assets/fonts/NOTICE.md"
cp recomp-ui/assets/common/img/NOTICE.md "$STAGE/assets/img/NOTICE.md"
sed "s/@VERSION@/$VERSION/" packaging/release/START_HERE-windows.txt | sed 's/$/\r/' > "$STAGE/START_HERE.txt"
cp psxrecomp/runtime/licenses/* "$STAGE/licenses/"
cp psxrecomp/LICENSE "$STAGE/licenses/psxrecomp-LICENSE"
cp psxrecomp/PERMISSIONS.md "$STAGE/licenses/psxrecomp-PERMISSIONS.md"
cp psxrecomp/THIRD_PARTY_ATTRIBUTION.md "$STAGE/licenses/psxrecomp-THIRD_PARTY_ATTRIBUTION.md"
cp recomp-ui/LICENSE "$STAGE/licenses/recomp-ui-LICENSE"
cp build-win/_deps/sdl3-src/LICENSE.txt "$STAGE/licenses/SDL3-LICENSE.txt"
{ echo "zlib $ZLIB_VERSION (statically linked)"; echo; cat "$ZLIB_PREFIX/LICENSE"; } > "$STAGE/licenses/zlib-LICENSE.txt"

python3 psxrecomp/tools/release_stage.py stage-toolchain --stage "$STAGE" \
    --recomp-dir "$ROOT/build-win-recompiler" --recomp-tools "$ROOT/psxrecomp/tools" \
    --recomp-include "$ROOT/psxrecomp/runtime/include" \
    --dl-cache "$CACHE/downloads" --platform win

# Only Windows' own DLLs (system + Universal CRT) may be imported.
for exe in "$STAGE/ISSDRecomp.exe" "$STAGE"/overlay_toolchain/psxrecomp-*.exe; do
    bad="$(x86_64-w64-mingw32-objdump -p "$exe" | awk '/DLL Name/ {print $3}' |
           grep -viE '^(api-ms-win-|kernel32|user32|gdi32|shell32|ole32|oleaut32|advapi32|ws2_32|winmm|imm32|version|setupapi|cfgmgr32|hid|dinput8|dwmapi|uxtheme|opengl32|iphlpapi|bcrypt|crypt32|comdlg32|shlwapi|dbghelp|secur32|winhttp|ntdll|rpcrt4|msvcrt|dxgi|d3d11|d3d12|xinput1_4|powrprof|winhttp|mswsock|dnsapi|userenv|psapi|wininet|normaliz|comctl32|cfgmgr32|hid)\.dll$' || true)"
    [[ -z "$bad" ]] || { echo "$exe imports non-system DLLs: $bad" >&2; exit 1; }
done

# --- zip -------------------------------------------------------------------------
zip_path="$ROOT/dist/$NAME.zip"
rm -f "$zip_path"
python3 - "$(dirname "$STAGE")" "$NAME" "$zip_path" <<'PY'
import os, sys, zipfile
root, name, out = sys.argv[1:]
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, dirs, files in os.walk(os.path.join(root, name)):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, root))
PY
(cd dist && sha256sum "$NAME.zip" > "$NAME.zip.sha256")
echo "Wrote dist/$NAME.zip ($(du -h "$zip_path" | cut -f1))"
