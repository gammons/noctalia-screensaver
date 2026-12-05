#!/usr/bin/env bash
# Build noctalia-saverd, install it to ~/.local and link the plugin into Noctalia.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
prefix="$HOME/.local"
plugin_link="$HOME/.local/share/noctalia/plugins/noctalia-screensaver"

# The bundled shader directory is baked in at configure time from the install
# prefix, so configure with the same prefix we install to.
cmake -S "$repo" -B "$repo/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$prefix"
cmake --build "$repo/build"
cmake --install "$repo/build" --prefix "$prefix"

if [ -e "$plugin_link" ] && [ ! -L "$plugin_link" ]; then
  echo "error: $plugin_link exists and is not a symlink; refusing to overwrite it." >&2
  echo "Move or remove it, then re-run this script." >&2
  exit 1
fi

mkdir -p "$(dirname "$plugin_link")"
ln -sfn "$repo/noctalia-screensaver" "$plugin_link"

# The binary is replaced on disk, but a running renderer keeps the old one;
# the plugin's service relaunches it.
if pgrep -x noctalia-saverd >/dev/null; then
  pkill -x noctalia-saverd || true
  echo "Restarted the running noctalia-saverd; the plugin service relaunches it."
fi

echo
echo "Installed noctalia-saverd to $prefix/bin and linked the plugin:"
echo "  $plugin_link -> $repo/noctalia-screensaver"
echo
echo "Enable the plugin with:"
echo "  noctalia msg plugins enable gammons/noctalia-screensaver"
echo
echo "Then fetch MilkDrop presets with scripts/fetch-presets.sh and set up the lock"
echo "screen widget as described in noctalia-screensaver/README.md."
