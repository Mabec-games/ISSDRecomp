# Local setup

PSXRecomp and recomp-ui are checked out as root-level submodules; recomp-net and the framework's shared cores are initialized recursively. Their pinned commit IDs are recorded in `framework_pins.txt`.

The current framework probe accepted the supplied CUE/BIN. It warns generically about one-track dumps, but this disc is represented as one track and the generated netplay gate requires exactly one track plus the matching TOC fingerprint.

## Build status

The two existing offline-tool unit tests are now listed in the pinned PSXRecomp checkout's `recompiler/CMakeLists.txt`. The test-registration audit passed and both emitter programs built. This local framework edit makes the submodule dirty, so the current playtest build uses `--allow-dirty` and its artifact is not suitable for publication.

`scripts/package_release.sh` now verifies the configured CUE against `game.toml` and extracts `disc/SLES_005.11` before invoking the shared release builder. Game-code generation succeeded (349 generated shards). Runtime CMake then attempted to fetch the framework's pinned libwebp source from `codeload.github.com`, but DNS is blocked in this agent environment. Retry the playtest command in a network-enabled terminal:

```sh
./scripts/package_release.sh --channel playtest --platform linux --allow-dirty
```

The first-pass seed list is expected to grow as runtime-loaded code and overlays are discovered. Native 16:9 work also remains outstanding.
