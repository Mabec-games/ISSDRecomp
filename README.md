<p align="center">
  <img src="docs/images/logo.png" alt="International Superstar Soccer Deluxe" width="720">
</p>

<h1 align="center">International Superstar Soccer Deluxe Recomp</h1>

<p align="center">
  A native PC port of <b>International Superstar Soccer Deluxe</b> (PlayStation, Europe, SLES-00511),<br>
  built with <a href="https://github.com/RetroPortingToolKit/psxrecomp">PSXRecomp</a> static recompilation.
</p>

<p align="center">
  <img src="docs/images/match-16x9.png" alt="A match in native 16:9 with the HUD at the screen edges" width="100%">
</p>

The game's MIPS code is translated to C ahead of time and compiled into a native
executable. There is no emulator core at runtime. You provide your own disc
image: the game's graphics, audio and FMV are read from it.

## Features

- **Native 16:9 widescreen**: matches show more of the pitch instead of a
  stretched 4:3 picture. The extra tiles, rain and snow, the screen fades and
  the coin-toss stadium are drawn into the wider view. Menus, FMV and other 2D
  screens stay 4:3. Experimental and off by default; turn it on in the launcher.
- **Your own HUD layout**: *Screen edges* (score and clock in the top corners,
  name plates in the bottom corners, radar centred), *Original* (the game's
  centred layout) or *Hidden*. It can be changed mid-match. Online, each player
  keeps their own layout.
- **Online and local two-player**: rollback netplay through the lobby, or
  peer-to-peer with a room code over the internet or a LAN. See
  [Online play](#online-play).
- **Launcher**: disc setup, controllers, display options, mods and netplay in
  one place. Internal resolution goes from 1x up to 32x (4x by default).
- **Runs on Linux, Steam Deck and Windows**: the AppImage is built against
  Valve's Steam Runtime, so it runs on SteamOS and on any x86_64 distribution
  with glibc 2.30 or newer. The Windows build is a portable zip: nothing to
  install, and everything it writes stays in its own folder.

<p align="center">
  <img src="docs/images/coin-toss-16x9.png" alt="The coin toss in the World Stadium, widened to 16:9" width="100%">
</p>

## Online play

<p align="center">
  <img src="docs/images/online-lobby.png" alt="The launcher's online room: player seats, room codes and chat" width="720">
</p>

Two players can play a match online or on the same network straight from the
launcher.

- **Room codes (peer-to-peer):** the host opens a room and gets two codes, one
  for the **LAN** (same network) and one for the **internet**. Send the right
  code to the other player and they paste it into **Join Direct**. **New code**
  makes a fresh pair, for example after sharing a code by mistake.
- **Online lobby:** the lobby browser shows who is online for this game and
  has its own chat, for finding someone to play.
- **Seats:** the room shows each player's slot (P1/P2), status and latency.
  Drag a row to move a player to the other seat; the host can kick a player.
- **Chat:** everyone in the room can message each other before the match.
- **Rollback netcode:** local inputs respond immediately. When the other
  player's input arrives late, the game rewinds and replays the frames in
  between, so a match stays responsive over the internet.
- **Same game on both sides:** both players need the same disc image, which
  is checked when joining. The host's choices apply to the whole match: BIOS
  (the room shows which one, e.g. OpenBIOS), memory cards and the 16:9 view.
  A guest plays from a copy of the host's cards, so the guest's own cards are
  never written. Save states from an OpenBIOS session and an SCPH-1001 session
  can't be loaded in each other.
- **Your own screen:** the HUD layout and internal resolution are each
  player's own choice, so they never need to match.

## What you need

- A dump of **International Superstar Soccer Deluxe (Europe)**, SLES-00511, as
  a single-track CUE/BIN. The launcher checks the image on first start.
- A controller, or the keyboard. The game reads digital pads only, so the pad
  mode is fixed to digital.
- A reasonably fast processor. The limit is one CPU core, not the graphics
  card: a mid-range CPU from about 2019 or newer (Intel Core i5 10th
  generation, AMD Ryzen 5 3000 series or newer) or a Steam Deck runs it at
  full speed. Low-power chips such as Intel Celeron, Pentium Silver or Atom
  run it at roughly half speed, with choppy sound; the launcher warns once
  when its quick CPU test finds such a processor. Press **F** in game for an
  FPS readout (PAL runs at 50).
- Windows: Windows 10 or 11 (64-bit) and a graphics driver with OpenGL 3.3.

## Playing

**Linux / Steam Deck**

1. Download `ISSDRecomp-<version>-linux-x86_64.AppImage`, make it executable
   and start it:
   ```sh
   chmod +x ISSDRecomp-*-linux-x86_64.AppImage
   ./ISSDRecomp-*-linux-x86_64.AppImage
   ```
2. Point the launcher at your `.cue` file. OpenBIOS is used unless you pick
   your own retail BIOS dump.
3. Optional: turn on **Widescreen 16:9** and choose a **HUD layout** on the
   launcher's mods card.

On Steam Deck, add the AppImage to Steam as a non-Steam game from Desktop Mode.
Settings, saves and memory cards are stored in `~/.local/share/ISSDRecomp/`.

**Windows**

1. Unzip `ISSDRecomp-<version>-windows-x64.zip` anywhere you can write to (not
   `C:\Program Files`) and run `ISSDRecomp.exe`.
2. Set up the disc (and optionally a BIOS) as above. `START_HERE.txt` in the
   zip has the details.

The Windows build is portable: settings, saves, memory cards and caches stay in
the unzipped folder, and nothing is written to AppData. To move it, copy the
folder; to remove it, delete the folder. The executable is not signed, so
SmartScreen may ask once ("More info", then "Run anyway").

**In a match:** **Select** opens the pause menu (Resume, Replay, Quit).

## Building from source

Clone with the framework submodules. They point at forks
([psxrecomp](https://github.com/Mabec-games/psxrecomp),
[recomp-ui](https://github.com/Mabec-games/recomp-ui), branch `issd-recomp`)
that carry the changes this game needs on top of RetroPortingToolKit's
upstream:

```sh
git clone --recursive https://github.com/Mabec-games/ISSDRecomp.git
cd ISSDRecomp
```

The disc is local and gitignored (`disc/` holds the CUE and a symlink to its BIN).
From this directory:

```sh
./psxrecomp/tools/ci/build_emitters.sh
python3 psxrecomp/psxrecomp_cli.py generate \
  --config game.toml --project-root . \
  --disc 'disc/International Superstar Soccer Deluxe (Europe).cue'
python3 psxrecomp/psxrecomp_cli.py rebuild \
  --config game.toml --project-root . --build-dir build-release --no-pgo
```

The framework's [title project guide](https://github.com/RetroPortingToolKit/psxrecomp/blob/master/docs/GAME_PROJECT_SETUP.md)
describes the generation and rebuild stages.

### Portable Linux AppImage (SteamOS / Steam Deck)

```sh
bash scripts/package_appimage_steamrt.sh --channel public --work-dir build-package/steamrt
```

This runs the normal release build (`scripts/package_release.sh --platform linux`)
inside Valve's Steam Runtime 3 "sniper" SDK (Debian 11, GCC 14) in a rootless
`bwrap` container. A build made directly on a current distribution would need
that distribution's glibc and would not start on SteamOS.

- Needs `bwrap` (bubblewrap) and a portable CPython 3.10 or newer, for example
  from `uv python install 3.12`, or set `ISSD_APPIMAGE_PYTHON`.
- The first run downloads the SDK (about 1.2 GB) to `~/.cache/issd-appimage`
  and checks it against Valve's published checksum.
- The C++ runtime is linked statically, and SDL2/SDL3 come from the Steam
  Runtime.
- Add `--allow-dirty` to package uncommitted changes. The release manifest
  records them.

The AppImage and its `.sha256` are written to `dist/`.

### Portable Windows zip (cross-built on Linux)

```sh
bash scripts/package_windows_zip.sh
```

Builds the game with MinGW-w64 (GCC) and the recompiler tools for the bundled
BIOS toolchain, stages the portable folder (see the script header for its
contents) and writes `dist/ISSDRecomp-v<version>-windows-x64.zip`. It downloads
a pinned zlib and the pinned Python/TinyCC used by the toolchain, each checked
against its SHA-256. The result imports only Windows' own DLLs.

## Project layout

| Path | Contents |
| --- | --- |
| `game.toml` | Title configuration: disc identity, recompiler, runtime, netplay, launcher |
| `src/issd_widescreen.c` | Native 16:9: side-band pitch tiles, wrapped weather, fades and stadium decorations |
| `src/issd_hud.c` | HUD layouts (Screen edges / Original / Hidden) |
| `src/issd_netplay.c` | Online match profile: the host's widescreen choice for both players |
| `src/issd_portable.c` | Windows: keeps every file the game writes in its own folder |
| `mods/preloaded/` | The Widescreen and Match HUD packages shown in the launcher |
| `packaging/` | Release configuration, AppRun and desktop entry |
| `scripts/` | Release and AppImage packaging wrappers |
| `psxrecomp/`, `recomp-ui/` | Framework and launcher UI (submodules) |

## Contributors

<a href="https://github.com/Mabec-games"><img src="https://github.com/Mabec-games.png?size=80" width="64" height="64" alt="Mabec-games"></a>

- [**Mabec-games**](https://github.com/Mabec-games): project lead, ISS Deluxe recompilation, widescreen, HUD, online play and releases.

Built on [PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp) and
[recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui) by RetroPortingToolKit.

## Legal

This repository contains no game code, graphics or audio from the original:
the game's C code is generated locally from your own disc into `generated/`,
which is not committed. You must own the game and provide your own disc image. International Superstar
Soccer Deluxe is a trademark of Konami. This project is not affiliated with or
endorsed by Konami.
