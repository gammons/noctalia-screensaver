# Favorites, Hide, and Audition Mode Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let the user favorite/hide visuals with single keys in the preview, play favorites only via a setting, step backward, and start every viewing session on a new item.

**Architecture:** The Luau plugin owns `library.json` (favorites + hidden item keys) and edits it from audition-key commands; `noctalia-saverd` reads it at start and on `SIGHUP`, filters its rotation pool (`--play all|favorites`), announces each item's stable key (`itemkey <key>`), steps back on `SIGUSR2`, and advances on the first frame request after a ≥ 10 s gap.

**Tech Stack:** C++20 / CMake / Catch2 (existing), nlohmann/json 3.11.3 via FetchContent (new, header-only), Python 3 integration test (existing), Luau Noctalia plugin API 50 (existing).

**Spec:** `docs/superpowers/specs/2026-12-06-favorites-design.md` (extends `docs/superpowers/specs/2026-12-06-noctalia-screensaver-design.md`)

## Global Constraints

- Item key formats (byte-exact): `milkdrop:<path relative to preset_dir>`, `shader:bundled/<file name>`, `shader:user/<path relative to shader_dir>`; `--only` items: `milkdrop:<file name>` / `shader:only/<file name>`. `/` separators, UTF-8 verbatim.
- `library.json` = `{ "version": 1, "favorites": [<string>...], "hidden": [<string>...] }`; path `noctalia.pluginDataDir() .. "/library.json"`; written only by the plugin, atomically (temp + rename); saverd only reads. Key in both lists → hidden wins. Unknown keys preserved.
- saverd flags: `--library <path>`, `--play all|favorites` (default `all`).
- New status lines: `itemkey <key>` immediately after every `item <kind> <name>`; `warn no-favorites <detail>`; `warn library-invalid <detail>`. `current` file = two lines: name, key.
- Signals: `SIGUSR1` next (unchanged), `SIGUSR2` previous, `SIGHUP` reload library.
- History: last 20 shown items. New-session gap: ≥ 10 s without any REQUEST.
- Plugin setting `play`: select `all` ("All") / `favorites` ("Favorites only"), default `all`.
- Audition keys: `F` toggle favorite, `X` hide, `Right` next, `Left` previous, `Escape` close. HUD hint text: `F ♥   X hide   ← →   Esc`. HUD fades after 3 s without keys; transient messages ~1.5 s ("Favorited", "Unfavorited", "Hidden", "No item yet").
- New IPC events: `favorite`, `hide`, `prev`, `unhide-all` (existing `next`, `info`, `preview show|hide` unchanged).
- Never edit the human's Noctalia idle config while the session is locked or a screen-off behavior is active.

## Review Focus

1. **Preset dir given with a trailing slash / `~` / via symlink** — the same preset must get the same key, or favorites silently vanish. → Task 1 test `key is stable across preset_dir spellings`.
2. **Hand-edited `library.json` with duplicates or extra fields** — expected to load (duplicates collapse, extra fields ignored); only wrong types make it invalid. → Task 1 test `library tolerates duplicates and extra fields`.
3. **Hiding the last remaining favorite while in favorites mode** — expected: playback falls back to all with `warn no-favorites`, never black. → Task 2 test `hiding last favorite falls back to all`.
4. **Several F/X presses in a row (SIGHUP burst) during a fade** — expected: no crash, final pool reflects the last file contents, at most one pending switch. → Task 3 test `reload burst during fade`.
5. **Previous after the history item was hidden** — expected: skips it (no hidden item ever plays). → Task 2 test `previous skips hidden history entries`.

---

## File Structure

```
saverd/CMakeLists.txt              + FetchContent nlohmann_json; new sources/tests
saverd/src/content.{hpp,cpp}       Item gains `key`; discover() fills it; Rotation: setItems(), previous(), history
saverd/src/library.{hpp,cpp}       NEW: Library, loadLibrary(), buildPool()
saverd/src/options.{hpp,cpp}       PlayMode, --library, --play
saverd/src/saver.{hpp,cpp}         previous(), beginNewSession(), poolChanged(); announce prints itemkey + 2-line current
saverd/src/main.cpp                SIGHUP/SIGUSR2, library load/reload, new-session gap detection
saverd/tests/test_library.cpp      NEW
saverd/tests/test_content.cpp      + key/rotation tests
saverd/tests/test_saver.cpp        + previous/new-session/reload tests
saverd/tests/test_options.cpp      + flag tests
saverd/tests/integration/stream_client.py  + itemkey/SIGHUP/SIGUSR2/no-favorites checks
noctalia-screensaver/plugin.toml   + `play` setting; version 0.3.0
noctalia-screensaver/lib/library.luau  NEW: load/save/toggle/hide/unhideAll
noctalia-screensaver/lib/config.luau   buildArgv adds --library/--play; parseStatus unchanged
noctalia-screensaver/service.luau  itemkey tracking, library ops, new commands/IPC, state publishing
noctalia-screensaver/preview.luau  (or new panel entry, per spike) audition keys + HUD
noctalia-screensaver/widget.luau   tooltip ♥
noctalia-screensaver/translations/en.json  new strings
README.md, noctalia-screensaver/README.md  Favorites & audition section
docs/superpowers/spikes/2026-12-06-preview-keys.md  spike findings
```

---

### Task 0: Spike — keys in the preview (throwaway, needs the human)

Controller-run (human presses keys). Nothing but the findings doc is committed.

- [ ] **Step 1:** In a scratch copy of `noctalia-screensaver/preview.luau` (temporarily in the live plugin dir; revert afterwards), add `onKeyEvent = function(chord, pressed) noctalia.log("SPIKEKEY " .. chord .. " " .. tostring(pressed)) end` and `onTextInput = function(t) noctalia.log("SPIKETEXT " .. t) end` to the pixelStream, and remove `onPointerDown = hide` / `onClick = hide` (keep Escape working via `onKeyEvent` chord `Escape`, plus an IPC `preview hide` fallback).
- [ ] **Step 2:** Human opens the preview and presses F, X, Left, Right, Escape without clicking; then clicks once and presses them again. Record from `journalctl --user -u noctalia` which keys arrived and whether a click was needed.
- [ ] **Step 3 (only if Step 2 delivered nothing):** Prototype option (b): a `[[panel]]` entry `audition` with `capture_keys = ["f","x","Left","Right","Escape"]` (exact chord syntax per https://docs.noctalia.dev/noctalia/plugins/development/manifest/), `layer = "overlay"`, sized to the output, containing the same pixelStream; check full coverage (bar hidden) and `onKey` delivery.
- [ ] **Step 4:** Write `docs/superpowers/spikes/2026-12-06-preview-keys.md`: chosen option, exact chord strings received (e.g. `"f"` vs `"F"`, `"Left"`), whether click-to-focus is needed, how Escape/close works. Revert scratch changes. Commit the doc: `docs: record preview key-input spike findings`.
- [ ] **Step 5 (gate):** If neither option delivers keys, stop and ask the human (fallback: IPC/keybind-only favoriting; Tasks 1–4 still apply, Task 5 shrinks to keybind docs).

---

### Task 1: Item keys and library loading (saverd)

**Files:**
- Create: `saverd/src/library.hpp`, `saverd/src/library.cpp`, `saverd/tests/test_library.cpp`
- Modify: `saverd/src/content.hpp`, `saverd/src/content.cpp` (Item `key`; `discover()` fills it), `saverd/CMakeLists.txt` (FetchContent `nlohmann_json` 3.11.3, include as SYSTEM; add sources/tests), `saverd/tests/test_content.cpp`

**Interfaces:**
- Consumes: `Item`, `discover(const Options&, bool)`, `Options` (Task-1-era fields).
- Produces:
  ```cpp
  // content.hpp
  struct Item { enum class Kind { Milkdrop, Shader } kind; std::filesystem::path path; std::string key; std::string name() const; };
  // library.hpp
  struct Library { std::unordered_set<std::string> favorites, hidden; };
  struct LibraryLoad { Library library; std::optional<std::string> error; }; // error set => library empty
  LibraryLoad loadLibrary(const std::filesystem::path& path); // missing file => empty, no error
  ```

- [ ] **Step 1: Write failing tests**
  - `test_content.cpp`:
    - `discover assigns keys`: fixture `presets/A/x.milk`, `presets/y.milk`, bundled `aurora.glsl`, user dir `mine/z.glsl` → keys `milkdrop:A/x.milk`, `milkdrop:y.milk`, `shader:bundled/aurora.glsl`, `shader:user/mine/z.glsl` (user dir = shader_dir root containing `mine/`).
    - `key is stable across preset_dir spellings` (Review Focus 1): same tree discovered via `dir`, `dir/`, and a symlink to `dir` → identical keys (the key is only the path relative to the root, computed after normalising both root and item path with `weakly_canonical`, so the root's spelling never leaks into the key).
    - `only items get only keys`: `--only /tmp/…/q.glsl` → `shader:only/q.glsl`; `.milk` → `milkdrop:q.milk`.
    - `keys keep unusual characters`: `a b ü's.milk` → `milkdrop:a b ü's.milk`.
  - `test_library.cpp`:
    - `missing library is empty without error`.
    - `valid library loads`: `{"version":1,"favorites":["milkdrop:a.milk"],"hidden":["shader:bundled/plasma.glsl"]}` → sets contain those.
    - `library tolerates duplicates and extra fields` (Review Focus 2): duplicate strings, extra top-level key `"note"` → loads, no error.
    - `invalid json is an error`, `wrong version is an error` (`"version":2`), `non-string entry is an error` (`"favorites":[1]`), `missing lists are empty` (`{"version":1}` → no error, empty).
- [ ] **Step 2: Run — expect FAIL.** `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
- [ ] **Step 3: Implement** key assignment in `discover()` (root-relative generic path, `/` separators) and `loadLibrary()` with nlohmann/json (`json::parse(..., nullptr, /*allow_exceptions=*/false)`; error strings are short human text).
- [ ] **Step 4: Run — expect PASS**; also `build-noprojectm` builds and passes.
- [ ] **Step 5: Commit** — `feat(saverd): stable item keys and library loading`

---

### Task 2: Pool filtering, play mode, history (saverd)

**Files:**
- Modify: `saverd/src/library.{hpp,cpp}` (add `buildPool`), `saverd/src/content.{hpp,cpp}` (Rotation `setItems`, `previous`, history), `saverd/src/options.{hpp,cpp}` (`PlayMode`, `--library`, `--play`), tests `test_library.cpp`, `test_content.cpp`, `test_options.cpp`

**Interfaces:**
- Consumes: Task 1 `Item::key`, `Library`.
- Produces:
  ```cpp
  enum class PlayMode { All, Favorites };                 // options.hpp
  // Options gains: std::string libraryPath; PlayMode play = PlayMode::All;
  struct PlayPool { std::vector<Item> items; std::vector<std::string> warnings; }; // warnings: "no-favorites"
  PlayPool buildPool(const std::vector<Item>& discovered, const Library& lib, PlayMode play); // library.hpp
  // Rotation additions (content.hpp):
  bool setItems(std::vector<Item> items);   // rebuild pools; returns true if the current item is no longer present (or rotation was empty)
  const Item* previous();                   // step back through history (max 20), skipping keys not in the pool; nullptr if none (current unchanged)
  ```
  `--only` items bypass the library (main skips `buildPool` when `Options::only` is set).

- [ ] **Step 1: Write failing tests**
  - `test_options.cpp`: `--play favorites` → `PlayMode::Favorites`; `--play bogus` rejected; `--library /x/library.json` stored; defaults `PlayMode::All`, empty library path.
  - `test_library.cpp` (`buildPool`):
    - `all minus hidden`; `favorites minus hidden`; `key in both lists is hidden`.
    - `empty favorites falls back to all with warning`: favorites mode, no favorites → all items, warnings == `{"no-favorites"}`.
    - `hiding last favorite falls back to all` (Review Focus 3): favorites={a}, hidden={a} → all-minus-hidden, warning `no-favorites`.
    - `all hidden yields empty pool without warning`.
  - `test_content.cpp` (`Rotation`):
    - `previous returns earlier items in order`: ordered rotation a,b,c; advance twice → current c; previous → b; previous → a; previous → nullptr and current stays a.
    - `history is bounded at 20`: 25 advances over 30 items; 20 `previous()` calls succeed, the 21st returns nullptr.
    - `previous skips hidden history entries` (Review Focus 5): show a,b,c; `setItems` without b; previous from c → a.
    - `setItems reports removed current`: current b; setItems without b → true; with b → false and current still b.
- [ ] **Step 2: Run — expect FAIL.**
- [ ] **Step 3: Implement.** `advance()` pushes the outgoing current onto history (deque, cap 20). `previous()` pops until it finds a key present in the pool; it does not push onto history. `setItems` rebuilds per-kind pools/bags with the existing rules and drops history entries only lazily (skipped in `previous()`).
- [ ] **Step 4: Run — expect PASS.**
- [ ] **Step 5: Commit** — `feat(saverd): play mode, hidden filtering, rotation history`

---

### Task 3: Saver and main loop integration (saverd)

**Files:**
- Modify: `saverd/src/saver.{hpp,cpp}`, `saverd/src/main.cpp`, `saverd/tests/test_saver.cpp`, `saverd/tests/integration/stream_client.py`

**Interfaces:**
- Consumes: Tasks 1–2 (`loadLibrary`, `buildPool`, `Rotation::setItems/previous`, `Options::libraryPath/play`).
- Produces:
  ```cpp
  void Saver::previous();                     // like next(), but rotation_.previous(); no-op if it returns nullptr; shares the one-pending latch with next()
  void Saver::beginNewSession(double tSeconds); // advance to the next item immediately (no fade-out), fade in from black; resets the item clock
  void Saver::poolChanged(bool currentRemoved); // after rotation.setItems: empty -> black + "warn item-failed all" once; removed -> behaves like next(); previously exhausted and now non-empty -> load current with fade-in
  ```
  Status: `announce()` prints `item <kind> <name>` then `itemkey <key>`; writes `current` as `<name>\n<key>\n` (atomic, as today).
  main: blocks/handles `SIGHUP` (reload: `loadLibrary` → print `warn library-invalid <error>` if error → `buildPool` from the cached discovery → print pool warnings → `rotation.setItems` → `saver.poolChanged`) and `SIGUSR2` (`saver.previous()`); startup does the same load before constructing Rotation; tracks the steady-clock time of the last REQUEST across all clients and calls `saver.beginNewSession(activeT)` when a REQUEST arrives ≥ 10 s after the previous one (not for the very first REQUEST after startup).

- [ ] **Step 1: Write failing tests**
  - `test_saver.cpp` (GPU rig as existing tests; two bundled shaders + plasma):
    - `previous returns to the prior item` (after `next()` and the fade completes, `previous()` + fade → first item again).
    - `previous during fade is latched once` (`next()` then `previous()` during fade-out → only one pending action executes).
    - `new session starts the next item` (current A at t=5 → `beginNewSession(5.0)` → current B; frame at t=5.0 darker than t=6.0 (fade-in); item clock restarted: no switch before t=5+duration).
    - `pool change removing current switches item`; `pool change to empty goes black and warns once` (capture via `status::setSinkForTesting`); `pool restored after empty resumes`.
    - `reload burst during fade` (Review Focus 4): during a fade-out call `poolChanged` 5× alternating pools → no throw; after the fade, current ∈ last pool.
    - `announce prints itemkey after item`: status lines `item shader plasma`, `itemkey shader:bundled/plasma.glsl` in that order.
  - `stream_client.py`: start with `--library <tmp>/library.json` (absent at first) and two shaders (`--shader-dir` pointing at a tmp dir with copies of plasma/aurora, mode shaders, no shuffle):
    - `itemkey` line follows each `item` line.
    - write library hiding the current key, `SIGHUP` → a new `item`/`itemkey` with a different key within 3 s.
    - `SIGUSR1` then `SIGUSR2` → the `itemkey` returns to the earlier key.
    - restart with `--play favorites` and empty favorites → stdout contains `warn no-favorites`.
    - `current` file has 2 lines (name, key).
    - new session: handshake + REQUEST, wait 11 s with no REQUEST, REQUEST → a new `itemkey` line appears (keep the overall test ≤ 45 s; raise the watchdog accordingly).
- [ ] **Step 2: Run — expect FAIL.** `cmake --build build && ctest --test-dir build --output-on-failure`
- [ ] **Step 3: Implement** per the Interfaces block.
- [ ] **Step 4: Run — expect PASS** (full suite + `build-noprojectm`).
- [ ] **Step 5: Commit** — `feat(saverd): library reload, previous, new-session advance, itemkey`

---

### Task 4: Plugin library, play setting, commands (Luau)

**Files:**
- Create: `noctalia-screensaver/lib/library.luau`
- Modify: `noctalia-screensaver/plugin.toml` (`play` setting; `version = "0.3.0"`), `catalog.toml` (version 0.3.0), `noctalia-screensaver/lib/config.luau` (`buildArgv` adds `--library <dataDir>/library.json` always and `--play <cfg.play>`), `noctalia-screensaver/service.luau`, `noctalia-screensaver/widget.luau`, `noctalia-screensaver/translations/en.json`

**Interfaces:**
- Consumes: saverd `itemkey`, `warn no-favorites`, `warn library-invalid`, signals `SIGHUP`/`SIGUSR2`.
- Produces (`lib/library.luau`):
  ```lua
  M.path() -> string                               -- pluginDataDir() .. "/library.json"
  M.load() -> lib, err?                            -- lib = { favorites = {[key]=true}, hidden = {[key]=true}, corrupt = bool }
  M.save(lib) -> ok, err?                          -- atomic (path..".tmp" then renameFile); if lib.corrupt, first rename the old file to "library.json.bad-<os.time()>" and clear the flag
  M.isFavorite(lib, key) -> bool
  M.toggleFavorite(lib, key) -> bool               -- new state
  M.hide(lib, key); M.unhideAll(lib)
  M.counts(lib) -> favorites, hidden               -- numbers
  ```
  Shared state published by the service: `saver.item = { kind, name, key, favorite }`, `saver.library = { favorites = n, hidden = n }`. Command ops accepted via `saver.cmd` and IPC: `favorite`, `hide`, `prev`, `unhide-all` (plus existing). Encoding uses `noctalia.json.encode/decode` (verify in https://docs.noctalia.dev/noctalia/plugins/development/runtime-api/); lists are written sorted for stable diffs.

Service behavior: on `itemkey` set `currentKey` and republish `saver.item`; `favorite`/`hide` with no `currentKey` → ignored and publish a transient `saver.flash = { text = "No item yet", n = nowMs() }`; otherwise update lib, `save`, send `SIGHUP` (`pkill -HUP -f noctalia-saverd.*<escaped socket>`), republish state, and flash "Favorited"/"Unfavorited"/"Hidden". `prev` → `pkill -USR2 …`. `unhide-all` → clear hidden, save, SIGHUP, `notify` with the count restored. `warn no-favorites` → one notification per launch ("No favorites yet — playing everything"). Corrupt file at load → one `notifyError`. Widget tooltip appends ` ♥` when `saver.item.favorite`.

- [ ] **Step 1:** Implement `lib/library.luau` and the manifest/translation/config changes.
- [ ] **Step 2:** Implement service + widget changes.
- [ ] **Step 3: Verify live** (do NOT lock; do NOT edit `~/.config/noctalia/*.toml` or `settings.toml`): `scripts/install.sh` (rebuild + restart); then via IPC `noctalia msg plugin gammons/noctalia-screensaver:daemon all favorite` → `library.json` contains the current key in `favorites`, tooltip shows ♥ (log the published state); `… all hide` → key in `hidden` and saverd announced a different `itemkey` (journal); `… all prev` → previous key announced; `… all unhide-all` → hidden empty + notification; write `{bad json` into `library.json`, reload plugin → one error notification, next `favorite` creates `library.json.bad-<time>` and a valid file. Set `play = favorites` is NOT done here by editing settings.toml — instead verify argv building by reading `pgrep -af noctalia-saverd` contains `--play all --library <path>`.
- [ ] **Step 4:** `ctest --test-dir build` still green.
- [ ] **Step 5: Commit** — `feat(plugin): favorites library, play setting, favorite/hide/prev commands`

---

### Task 5: Audition keys and HUD (Luau)

Re-read `docs/superpowers/spikes/2026-12-06-preview-keys.md` first; implement in whichever surface it chose (preview layer, or a new `[[panel]]` entry replacing the layer for `preview show`).

**Files:**
- Modify: `noctalia-screensaver/preview.luau` (or Create: `noctalia-screensaver/audition.luau` + manifest `[[panel]]` if the spike chose the panel), `noctalia-screensaver/plugin.toml`, `noctalia-screensaver/translations/en.json`

**Interfaces:**
- Consumes: `saver.item`, `saver.flash`, `config.sendCommand(op)` with ops `favorite`, `hide`, `next`, `prev`, `preview-hide`.

Behavior: key → op mapping per Global Constraints (chord strings exactly as recorded by the spike). HUD bottom-left over the stream: one-line ellipsized name, kind label (`MilkDrop` / `Shader`), `♥` when favorite, hint line verbatim `F ♥   X hide   ← →   Esc`; HUD `opacity` 1 on any key or item change, fading to 0 after 3 s (driven by `setNeedsFrameTick` or `update()` at ≥ 10 Hz while shown); `saver.flash` text shown ~1.5 s. Close: Escape always; click closes unless the spike required click-to-focus (then the hint keeps `Esc` and click focuses).

- [ ] **Step 1:** Implement.
- [ ] **Step 2: Verify live with the human** (controller coordinates; no locking): open preview; press F → HUD shows ♥ + "Favorited", `library.json` updated; X → "Hidden" and a new item; → / ← move; Esc closes; HUD fades after 3 s; screenshot (`grim -s 0.5`) shows the HUD legible and not covering more than the bottom-left area.
- [ ] **Step 3: Commit** — `feat(plugin): audition keys and HUD in preview`

---

### Task 6: Docs

**Files:**
- Modify: `README.md` (short "Favorites" section + keys table), `noctalia-screensaver/README.md` (full section: audition keys, `play` setting, `library.json` format and location, `unhide-all`, new IPC events and sway keybind examples, new status lines `itemkey`/`no-favorites`/`library-invalid` in Troubleshooting, new-session behavior)

- [ ] **Step 1:** Write the sections (facts must match Tasks 1–5 code).
- [ ] **Step 2:** Commit — `docs: favorites, hide, and audition mode`
