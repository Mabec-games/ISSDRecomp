# Local setup

PSXRecomp and recomp-ui are checked out as root-level submodules; recomp-net and the framework's shared cores are initialized recursively. Their pinned commit IDs are recorded in `framework_pins.txt`.

The current framework probe accepted the supplied CUE/BIN. It warns generically about one-track dumps, but this disc is represented as one track and the generated netplay gate requires exactly one track plus the matching TOC fingerprint.

## Current blocker

`build_emitters.sh` reaches CMake configuration, then stops at PSXRecomp's test-registration audit. It reports `tools/tests/test_audited_region_cache.py` and `tools/tests/test_debug_transport.py` as present but unregistered. No framework source was changed. The emitter build, game-code generation, and runtime build remain pending until this framework check is corrected or the project pins a revision without the issue.

After resolving that framework issue, build the emitters, generate game code, and rebuild the runtime. See `README.md` for the commands. The first-pass seed list is expected to grow as runtime-loaded code and overlays are discovered.
