#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Checks that game manifests carry the current shared fragments (tools/sync-manifest.py --check).
#
#   tools/manifest-check.sh [--bindings FRAGMENT]... MANIFEST.json...
#
# The fragments are packaging/settings-manifest.json plus every --bindings one (default: none; a GameCube game passes
# --bindings packaging/bindings-gamecube.json). Exits 1 when a manifest is out of date.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fragments=(--fragment "$root/packaging/settings-manifest.json")
while [[ ${1:-} == --bindings ]]; do
    [[ $# -ge 2 ]] || { echo "--bindings needs a file" >&2; exit 2; }
    fragments+=(--fragment "$2")
    shift 2
done
[[ $# -ge 1 ]] || { echo "usage: $0 [--bindings FRAGMENT]... MANIFEST.json..." >&2; exit 2; }

exec python3 "$root/tools/sync-manifest.py" "${fragments[@]}" --check "$@"
