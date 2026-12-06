#!/usr/bin/env bash
# Build the Linux AppImage inside Valve's Steam Runtime 3 "sniper" SDK
# (Debian 11, glibc 2.31), so the result runs on SteamOS / Steam Deck and on
# any x86_64 distribution with glibc 2.31 or newer (Ubuntu 20.04+, Debian 11+,
# Fedora 32+, Arch, ...). A build on the host would require the host's glibc.
#
#   scripts/package_appimage_steamrt.sh --channel playtest --allow-dirty
#
# Arguments go to scripts/package_release.sh (--platform linux is added).
# Needs bubblewrap (bwrap) with unprivileged user namespaces; no root.
#
# Cache (ISSD_APPIMAGE_CACHE, default ~/.cache/issd-appimage):
#   sdk.tar.gz   the SDK sysroot, downloaded once from repo.steampowered.com
#                and checked against Valve's SHA256SUMS
#   sniper-sdk/  the unpacked sysroot (the container's /)
#   home/        the container's $HOME (pinned packaging tools are cached here)
#   pyshim/      `tomli` for the SDK's Python 3.9, copied from the host's
#                standard-library tomllib (the same parser, pure Python)
#
# The C++ runtime is linked statically (LDFLAGS): a bundled libstdc++ older
# than the host's would break the host's OpenGL driver (Mesa links the host's
# libstdc++), and an unbundled newer one is not on older systems.
#
# The project is mounted at /work/ISSDRecomp: no spaces in the path (the PGO
# training step cannot take a build directory with spaces). The project's
# parent folder is mounted read-only at /work, so relative symlinks that leave
# the project (disc/*.bin -> ../../<dump folder>/) still resolve.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CACHE="${ISSD_APPIMAGE_CACHE:-$HOME/.cache/issd-appimage}"
SDK_URL="https://repo.steampowered.com/steamrt-images-sniper/snapshots/latest-container-runtime-depot"
SDK_FILE="com.valvesoftware.SteamRuntime.Sdk-amd64,i386-sniper-sysroot.tar.gz"
SYSROOT="$CACHE/sniper-sdk"
WORK=/work/ISSDRecomp

command -v bwrap >/dev/null || { echo "bubblewrap (bwrap) is required" >&2; exit 1; }
mkdir -p "$CACHE/home"

if [[ ! -x "$SYSROOT/usr/bin/cmake" ]]; then
    if [[ ! -f "$CACHE/sdk.tar.gz" ]]; then
        echo "Downloading the Steam Runtime sniper SDK (about 1.2 GB)..."
        curl -fL --retry 3 -o "$CACHE/sdk.tar.gz.part" "$SDK_URL/${SDK_FILE//,/%2C}"
        mv "$CACHE/sdk.tar.gz.part" "$CACHE/sdk.tar.gz"
    fi
    curl -fsSL "$SDK_URL/SHA256SUMS" -o "$CACHE/SHA256SUMS"
    want="$(awk -v f="$SDK_FILE" '$2 == f || $2 == "*" f {print $1}' "$CACHE/SHA256SUMS")"
    got="$(sha256sum "$CACHE/sdk.tar.gz" | cut -d' ' -f1)"
    if [[ -z "$want" || "$want" != "$got" ]]; then
        echo "SDK checksum mismatch (want '$want', got '$got'). Valve may have" >&2
        echo "published a newer snapshot: delete $CACHE/sdk.tar.gz and rerun." >&2
        exit 1
    fi
    echo "Unpacking the SDK..."
    rm -rf "$SYSROOT.part"
    mkdir -p "$SYSROOT.part"
    # Device nodes cannot be created unprivileged; bwrap supplies /dev.
    tar -xzf "$CACHE/sdk.tar.gz" -C "$SYSROOT.part" --no-same-owner --exclude='./dev/*' \
        --exclude='dev/*'
    chmod -R u+rwX "$SYSROOT.part"
    mv "$SYSROOT.part" "$SYSROOT"
fi

if [[ ! -f "$CACHE/pyshim/tomli/__init__.py" ]]; then
    tomllib_dir="$(python3 -c 'import os, tomllib; print(os.path.dirname(tomllib.__file__))')"
    rm -rf "$CACHE/pyshim"
    mkdir -p "$CACHE/pyshim/tomli"
    cp "$tomllib_dir"/*.py "$CACHE/pyshim/tomli/"
fi

# The SDK's Python is 3.9; the framework tools need 3.10+. Mount a relocatable
# python-build-standalone CPython (uv's, needs only glibc 2.17) at /opt/python.
# Override with ISSD_APPIMAGE_PYTHON=<install dir containing bin/python3>.
PYDIR="${ISSD_APPIMAGE_PYTHON:-}"
if [[ -z "$PYDIR" ]]; then
    PYDIR="$(ls -d "$HOME"/.local/share/uv/python/cpython-3.1[0-9]*-linux-x86_64-gnu 2>/dev/null | sort -V | tail -1 || true)"
fi
[[ -n "$PYDIR" && -x "$PYDIR/bin/python3" ]] || {
    echo "Need a portable CPython 3.10+ (e.g. 'uv python install 3.12'), or set ISSD_APPIMAGE_PYTHON" >&2
    exit 1
}

# GCC 14 (the SDK's newest) as plain gcc/g++: the packager takes them from PATH.
mkdir -p "$CACHE/gccbin"
for tool in gcc g++ cc c++; do
    case $tool in gcc|cc) target=gcc-14 ;; *) target=g++-14 ;; esac
    ln -sfn "/usr/bin/$target" "$CACHE/gccbin/$tool"
done

# sdl2-compat (the SDK's SDL2) loads SDL3 with dlopen(); bundle it explicitly.
sdl3="$(cd "$SYSROOT" && ls usr/lib/x86_64-linux-gnu/libSDL3.so.0 2>/dev/null || true)"
[[ -n "$sdl3" ]] || { echo "libSDL3.so.0 not found in the SDK" >&2; exit 1; }

exec bwrap \
    --bind "$SYSROOT" / \
    --dev /dev --proc /proc --tmpfs /tmp \
    --ro-bind /etc/resolv.conf /etc/resolv.conf \
    --ro-bind "$(dirname "$ROOT")" /work \
    --bind "$ROOT" "$WORK" \
    --bind "$CACHE/home" /home/builder \
    --ro-bind "$CACHE/pyshim" /opt/pyshim \
    --ro-bind "$CACHE/gccbin" /opt/gccbin \
    --ro-bind "$PYDIR" /opt/python \
    --unsetenv LD_LIBRARY_PATH --unsetenv PYTHONHOME \
    --setenv HOME /home/builder \
    --setenv PATH /opt/gccbin:/opt/python/bin:/usr/local/bin:/usr/bin:/bin \
    --setenv PYTHONPATH /opt/pyshim \
    --setenv PSX_RELEASE_PYTHON python3 \
    --setenv PSX_APPIMAGE_EXTRA_LIBRARIES "/$sdl3" \
    --setenv LDFLAGS "-static-libstdc++ -static-libgcc" \
    --chdir "$WORK" \
    --die-with-parent \
    bash scripts/package_release.sh --platform linux "$@"
