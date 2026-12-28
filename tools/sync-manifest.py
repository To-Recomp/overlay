#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keeps the shared settings fragments of To-Recomp/overlay in a game's recomplauncher.json.

The fragments (packaging/settings-manifest.json for what every platform shares, packaging/bindings-*.json for the
bindings of one platform) are the one description of the settings every recomp shows, in the launcher and in the
in-game overlay (docs/MANIFEST.md). A game copies them into its manifest with this tool. Entries with the fragments'
ids come first, in the fragments' order, and are replaced; every other `config` and `settings` entry (the game's own)
is kept after them, in its order. Nothing else in the manifest is touched; the file is written with 2-space indent,
UTF-8, a final newline.

    sync-manifest.py MANIFEST.json --fragment FRAGMENT.json [--fragment FRAGMENT.json]... [--keep ID]... [--skip ID]... [--check]

  --fragment F   a fragment: a JSON object with `config` and/or `settings` arrays (repeat for several; a later
                 fragment's entries come after an earlier one's)
  --keep ID      the game's own entry of that id stands for the fragments' one, at its place (repeat for several): a game
                 whose picture has fewer shapes, or other defaults
  --skip ID      leave that fragment entry out (repeat for several): a console whose runtime lacks the feature (the
                 language of the game on a console that has one language) does not get its row at all
  --check        change nothing; exit 1 and say which manifest is out of date
"""
import argparse
import json
import sys


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def merge(manifest, fragments, keep=(), skip=()):
    """Returns `manifest` with the fragments' `config` and `settings` entries first and the game's own after them."""
    out = dict(manifest)
    for part in ("config", "settings"):
        canon = []
        for fragment in fragments:
            canon += [e for e in fragment.get(part, []) if e["id"] not in skip]
        ids = [e["id"] for e in canon]
        duplicates = sorted({i for i in ids if ids.count(i) > 1})
        if duplicates:
            sys.exit("the fragments declare %s %s more than once" % (part, ", ".join(duplicates)))
        mine = {e.get("id"): e for e in manifest.get(part, []) if e.get("id") in keep}
        canon = [mine.get(e["id"], e) for e in canon]
        known = set(ids)
        own = [e for e in manifest.get(part, []) if e.get("id") not in known]
        if canon or own or part in manifest:
            out[part] = canon + own
    return out


def render(manifest):
    return json.dumps(manifest, indent=2, ensure_ascii=False) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fragment", action="append", required=True, metavar="F")
    ap.add_argument("--keep", action="append", default=[], metavar="ID")
    ap.add_argument("--skip", action="append", default=[], metavar="ID")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("manifests", nargs="+", metavar="MANIFEST.json")
    args = ap.parse_args()

    fragments = [load(path) for path in args.fragment]

    stale = []
    for path in args.manifests:
        with open(path, encoding="utf-8", newline="") as f:
            current = f.read()
        wanted = render(merge(json.loads(current), fragments, set(args.keep), set(args.skip)))
        if wanted == current:
            continue
        if args.check:
            stale.append(path)
        else:
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(wanted)
            print("updated", path)
    if stale:
        for path in stale:
            print("%s is out of date: run tools/sync-manifest.py" % path, file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
