#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
exec bash "${ROOT}/psxrecomp/tools/package_title_release.sh" \
  --root "${ROOT}" --config packaging/release.toml "$@"
