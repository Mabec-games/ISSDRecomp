# International Superstar Soccer Deluxe Recompilation

PSXRecomp title project for the European PlayStation release, SLES-00511.

## Current state

- PSXRecomp, recomp-ui, and nested netplay submodules are initialized and pinned.
- The disc probe found boot executable `SLES_005.11`, entry PC `0x8001827C`, and 3,439 initial function seeds.
- The launcher is configured for two players, setup flow, the supplied ISS Deluxe logo as its brand mark, and online netplay. It uses `ws://netplay.retcomm.net:8765` as the default lobby endpoint.
- The Linux release is configured as an AppImage using SDL2 for both the game runtime and launcher. The Windows build keeps the framework's SDL3 default.
- Native 16:9 still needs game-specific projection, culling, and HUD work. Keep 4:3 as the baseline until those changes are verified in-game.

`game.toml` pins the exact one-track CUE identity and TOC fingerprint for online matching. Both players need the same supported disc image.

## Build

The disc is local and gitignored. From this directory:

```sh
./psxrecomp/tools/ci/build_emitters.sh
python3 psxrecomp/psxrecomp_cli.py generate \
  --config game.toml --project-root . \
  --disc 'disc/International Superstar Soccer Deluxe (Europe).cue'
python3 psxrecomp/psxrecomp_cli.py rebuild \
  --config game.toml --project-root . --build-dir build-release --no-pgo
```

The framework's [title project guide](https://github.com/RetroPortingToolKit/psxrecomp/blob/master/docs/GAME_PROJECT_SETUP.md) describes the generation and rebuild stages. Generated game C belongs in `generated/` for release builds.

## Linux AppImage release

Build the Linux AppImage with the framework release builder:

```sh
./scripts/package_release.sh --channel playtest --platform linux
```

The release configuration selects SDL2 for the Linux launcher and game runtime. The resulting AppImage is written to `dist/`.

## Local disc

`disc/` contains the supplied CUE and a local symlink to its BIN. Disc and BIOS files are excluded from Git.
