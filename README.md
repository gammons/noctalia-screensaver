# Noctalia Screensaver

A Noctalia v5 plugin that plays MilkDrop
presets (via projectM) and GLSL shaders on the lock screen, behind the login box.

- `plugin/` – the Noctalia plugin (service, lock screen canvas widget, preview layer)
- `saverd/` – `noctalia-saverd`, the C++20 renderer the plugin supervises
- `scripts/install.sh` – build, install to `~/.local`, link the plugin
- `scripts/fetch-presets.sh` – download the Cream of the Crop MilkDrop preset pack

```sh
scripts/install.sh
noctalia msg plugins enable gammons/noctalia-screensaver
scripts/fetch-presets.sh
```

Then follow the lock screen and idle setup in **[plugin/README.md](plugin/README.md)**,
which also covers settings, IPC, writing shaders and troubleshooting.

MIT licensed.
