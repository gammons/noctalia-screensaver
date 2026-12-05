#!/usr/bin/env bash
# Fetch the Cream of the Crop MilkDrop preset pack (or update an existing copy).
# Usage: fetch-presets.sh [DEST]
set -euo pipefail

url="https://github.com/projectM-visualizer/presets-cream-of-the-crop"
dest="${1:-${XDG_DATA_HOME:-$HOME/.local/share}/noctalia-screensaver/presets}"

if [ -d "$dest/.git" ]; then
  git -C "$dest" pull --ff-only
elif [ -e "$dest" ] && [ -n "$(ls -A "$dest")" ]; then
  echo "error: $dest exists, is not empty and is not a git checkout; refusing to touch it." >&2
  exit 1
else
  mkdir -p "$(dirname "$dest")"
  git clone --depth 1 "$url" "$dest"
fi

count="$(find "$dest" -type f -name '*.milk' | wc -l)"
echo "$count .milk presets in $dest"
