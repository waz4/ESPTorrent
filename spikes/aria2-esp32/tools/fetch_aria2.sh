#!/bin/sh
# Fetches aria2 at a pinned commit into lib/aria2/upstream (git-ignored) and
# applies the ESP32 patches in lib/aria2/patches. Run once before building.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
dst="$here/lib/aria2/upstream"
rev=9e7273583f83e881e3ec067b523ba88724088d2f  # aria2 master, 2026-06-25 (1.37.0+)

if [ ! -d "$dst/.git" ]; then
  git init -q "$dst"
  git -C "$dst" remote add origin https://github.com/aria2/aria2.git
fi
git -C "$dst" fetch -q --depth 1 origin "$rev"
git -C "$dst" checkout -q --force "$rev"
git -C "$dst" clean -qfd

for p in "$here"/lib/aria2/patches/*.patch; do
  [ -e "$p" ] || continue
  git -C "$dst" apply "$p"
  echo "applied $(basename "$p")"
done
echo "aria2 $rev ready in lib/aria2/upstream"
