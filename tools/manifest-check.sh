#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Checks that game manifests carry the current shared fragments (tools/sync-manifest.py --check).
#
#   tools/manifest-check.sh [--bindings FRAGMENT | --fragment FRAGMENT | --keep ID | --skip ID]... MANIFEST.json...
#
# The fragments are packaging/settings-manifest.json plus every --bindings (or --fragment) one: default none; a GameCube
# game passes --bindings packaging/bindings-gamecube.json, and --fragment packaging/features-manifest.json when its
# runtime implements the speed, capture, memory card and cheat pages. Exits 1 when a manifest is out of date.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fragments=(--fragment "$root/packaging/settings-manifest.json")
while [[ ${1:-} == --bindings || ${1:-} == --fragment || ${1:-} == --keep || ${1:-} == --skip ]]; do
    [[ $# -ge 2 ]] || { echo "$1 needs a value" >&2; exit 2; }
    case $1 in --keep|--skip) fragments+=("$1" "$2") ;; *) fragments+=(--fragment "$2") ;; esac
    shift 2
done
[[ $# -ge 1 ]] || { echo "usage: $0 [--bindings FRAGMENT | --fragment FRAGMENT | --keep ID | --skip ID]... MANIFEST.json..." >&2; exit 2; }

exec python3 "$root/tools/sync-manifest.py" "${fragments[@]}" --check "$@"
