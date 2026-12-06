#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CUE="${ROOT}/disc/International Superstar Soccer Deluxe (Europe).cue"

# The shared release builder invokes psxrecomp-game directly. Make sure its
# [game].exe input exists by verifying the supplied dump and extracting the
# boot executable from the configured CUE first.
python3 "${ROOT}/psxrecomp/psxrecomp_cli.py" verify-disc \
  --config "${ROOT}/game.toml" --project-root "${ROOT}" --disc "${CUE}"
python3 "${ROOT}/psxrecomp/tools/new_project_layout/probe_disc.py" \
  "${CUE}" --write-boot-exe "${ROOT}/disc"

exec bash "${ROOT}/psxrecomp/tools/package_title_release.sh" \
  --root "${ROOT}" --config packaging/release.toml "$@"
