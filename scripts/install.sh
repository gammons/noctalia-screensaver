#!/usr/bin/env bash
# Build noctalia-saverd, install it to ~/.local and link the plugin into Noctalia.
# With --renderer-only the plugin is not linked (use it when the plugin comes from a
# Noctalia plugin source: a local link would shadow the source's copy).
set -euo pipefail

usage() {
  echo "usage: $0 [--renderer-only]" >&2
  echo "  --renderer-only  build and install noctalia-saverd only; skip the plugin symlink" >&2
}

link_plugin=1
for arg in "$@"; do
  case "$arg" in
    --renderer-only) link_plugin=0 ;;
    *)
      usage
      exit 2
      ;;
  esac
done

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
prefix="$HOME/.local"
plugin_link="$HOME/.local/share/noctalia/plugins/screensaver"
old_plugin_link="$HOME/.local/share/noctalia/plugins/noctalia-screensaver"

if [ "$link_plugin" = 1 ] && [ -e "$plugin_link" ] && [ ! -L "$plugin_link" ]; then
  echo "error: $plugin_link exists and is not a symlink; refusing to overwrite it." >&2
  echo "Move or remove it, then re-run this script." >&2
  exit 1
fi

# The bundled shader directory is baked in at configure time from the install
# prefix, so configure with the same prefix we install to.
cmake -S "$repo" -B "$repo/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$prefix"
cmake --build "$repo/build"
cmake --install "$repo/build" --prefix "$prefix"

if [ "$link_plugin" = 1 ]; then
  mkdir -p "$(dirname "$plugin_link")"
  ln -sfn "$repo/screensaver" "$plugin_link"
fi

# The plugin id used to be gammons/noctalia-screensaver; drop the old link when
# it points into this checkout so the two copies do not both load.
if [ -L "$old_plugin_link" ] && [ "$(readlink "$old_plugin_link")" = "$repo/noctalia-screensaver" ]; then
  rm "$old_plugin_link"
  echo "Removed the old plugin link $old_plugin_link"
fi

# The binary is replaced on disk, but a running renderer keeps the old one;
# the plugin's service relaunches it.
if pgrep -x noctalia-saverd >/dev/null && pkill -x noctalia-saverd; then
  echo "Stopped running noctalia-saverd; the plugin service relaunches it if enabled."
fi

echo
if [ "$link_plugin" = 1 ]; then
  echo "Installed noctalia-saverd to $prefix/bin and linked the plugin:"
  echo "  $plugin_link -> $repo/screensaver"
  echo
  echo "Enable the plugin with:"
  echo "  noctalia msg plugins enable gammons/screensaver"
  echo
  echo "Then fetch MilkDrop presets with scripts/fetch-presets.sh and set up the lock"
  echo "screen widget as described in screensaver/README.md."
else
  echo "Installed noctalia-saverd to $prefix/bin (plugin not linked: --renderer-only)."
  echo
  echo "Enable the plugin from your plugin source with:"
  echo "  noctalia msg plugins enable gammons/screensaver"
  echo
  echo "Then fetch MilkDrop presets with scripts/fetch-presets.sh and set up the lock"
  echo "screen widget as described in screensaver/README.md."
fi
