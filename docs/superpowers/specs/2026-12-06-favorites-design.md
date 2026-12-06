# Favorites, hide, and audition mode — Design

Date: 2026-12-06
Status: Draft, pending user review
Extends: `docs/superpowers/specs/2026-12-06-noctalia-screensaver-design.md`

## Goal

Let the user choose what the screensaver plays. While watching the preview
overlay, the user can favorite or hide the current visual with single keys
and step backward/forward. A setting switches the rotation (lock screen and
preview) between everything and favorites only. Hidden items never play.

Also fix a reported bug: clicking the preview shows the same visual every
time, because the rotation clock only advances while frames are rendered
and an item lasts `preset_duration` seconds of accumulated viewing.

Success criteria:

1. In the preview, **F** toggles favorite, **X** hides and skips, **← / →**
   go to the previous/next item, **Esc** (or a click) closes; a small HUD
   shows name, kind, ♥ state, and key hints.
2. With `play = favorites`, the lock screen and preview rotate only through
   favorites (minus hidden). With no favorites, everything plays and the user
   is told once.
3. Hidden items never play in either mode until unhidden.
4. Every preview open and every lock starts on a new item.
5. Favorites/hidden survive restarts, reinstalls, and plugin updates.
6. Nothing in this feature appears or accepts input on the lock screen.

## Approach

**Plugin owns the lists, saverd filters** (chosen over a saverd-owned
command socket, and over a plugin-only hack). The plugin already knows the
current item from saverd's status lines, so it edits a JSON file and signals
saverd; saverd re-reads the file and applies it in its (unit-tested) C++
rotation. No new socket protocol.

### Phase 0 — key-input spike (throwaway, gates the audition UI)

The preview is a `[[layer]]` (overlay, `keyboard = "exclusive"`) containing a
`ui.pixelStream`. Noctalia delivers keys to a pixelStream only while it has
keyboard focus, which it takes on click; today a click closes the preview.
Determine with the human present (they press keys):

- (a) Do keys reach the pixelStream's `onKeyEvent` / `onTextInput` in the
  exclusive-keyboard layer without a click? If only after a click, can the
  first click focus the stream (instead of closing), with Esc closing?
- (b) Fallback: a full-screen plugin `[[panel]]` (`capture_keys`, `onKey`)
  containing the same stream + HUD — can it cover the whole output (bar
  included) and receive F, X, Left, Right, Escape?

Pick the option that needs the fewest user actions (ideally: open preview,
press keys, no click). Record findings in
`docs/superpowers/spikes/2026-12-06-preview-keys.md`. If neither works,
stop and revisit (fallback: IPC/keybind-only favoriting).

## Data model

**Item key** — stable identity across restarts:

- `milkdrop:<path relative to preset_dir>`, e.g.
  `milkdrop:Rovastar/Harlequin's Fractal Encounter 2.milk`
- `shader:bundled/<file name>` for shaders from the bundled shader dir
- `shader:user/<path relative to shader_dir>` for user shaders
- `--only <path>` items: `milkdrop:<file name>` / `shader:only/<file name>`
  (dev/test use; not filtered by the library)

Paths use `/` separators and are stored verbatim (UTF-8, any characters
allowed in file names). Keys are compared byte-for-byte.

**`library.json`** in the plugin data dir
(`noctalia.pluginDataDir() .. "/library.json"`):

```json
{ "version": 1, "favorites": ["milkdrop:…"], "hidden": ["shader:bundled/plasma.glsl"] }
```

- Written only by the plugin, atomically (write temp file, rename).
- saverd only reads it.
- Keys not present on disk are ignored for playback but preserved.
- A key in both lists: hidden wins.

## Components

### saverd

- `--library <path>`: load lists at startup; reload on `SIGHUP`. Missing
  file = empty lists. Invalid JSON / wrong shape = empty lists plus
  `warn library-invalid <detail>` (once per load attempt). Never fatal.
- `--play all|favorites` (default `all`).
- **Pool** = discovered items (existing mode/dirs rules) − hidden; in
  `favorites` mode, ∩ favorites. If favorites mode yields an empty pool but
  `all` would not: use the `all` pool and print `warn no-favorites` (once per
  load). If the pool is empty after hiding: existing "nothing playable" path
  (`warn item-failed all`, black).
- **Status lines** (additive to the base spec): after every
  `item <kind> <name>` line, print `itemkey <key>`. The `current` file
  becomes two lines: name, then key.
- **History / previous**: keep the last 20 shown items. `SIGUSR2` = previous
  (skips entries no longer in the pool); with no earlier entry, it is a
  no-op. `SIGUSR1` = next (unchanged). Both use the existing transition
  rules (fade through black; MilkDrop→MilkDrop soft cut) and the existing
  `next()` latch during fades.
- **New-session advance**: when a REQUEST arrives after ≥ 10 s with no
  REQUEST (any client), advance to the next item before rendering
  (hard switch, no fade-out; the item starts fresh). Within a session the
  `preset_duration` rotation is unchanged.
- **Reload semantics**: on `SIGHUP`, reload lists and rebuild the pool. If
  the current item is no longer in the pool, advance (respecting an
  in-progress transition: the switch happens when it finishes). Shuffle bags
  are rebuilt from the new pool.

### Plugin

- New plugin setting `play` (select: `all` → "All", `favorites` →
  "Favorites only"; default `all`) → `--play`. `--library` is always passed.
- **Service**:
  - Tracks `currentKey` from `itemkey` lines; publishes `saver.item` as
    `{ kind, name, key, favorite = <bool> }` and `saver.library` as
    `{ favorites = <count>, hidden = <count> }`.
  - Owns `library.json`: load at start; `toggleFavorite(key)`,
    `hide(key)`, `unhideAll()`; atomic write; then `SIGHUP` to saverd
    (same process-matching approach as `next`).
  - Corrupt file on load: one notification, keep in-memory lists empty, and
    on the next write first rename the bad file to
    `library.json.bad-<unix time>`.
  - New IPC events (also usable from sway keybinds): `favorite` (toggle for
    current), `hide`, `prev`, `unhide-all`. Existing events unchanged.
  - Notifications: `warn no-favorites` → "No favorites yet — playing
    everything"; `warn library-invalid` → log only (the plugin's own load
    already notified).
- **Audition UI** (preview layer or panel, per the spike):
  - Keys: `F` toggle favorite · `X` hide (then saverd skips) · `Right` next ·
    `Left` previous · `Escape` close. Click closes (unless the spike requires
    click-to-focus, in which case Esc is the only close key and the HUD hint
    says so).
  - HUD: bottom-left, `ui.*` controls over the stream: name (one line,
    ellipsized), kind label, ♥ when favorite, hint line
    `F ♥   X hide   ← →   Esc`. Fades out after 3 s without keys; any key
    shows it again. Transient messages ("Favorited", "Hidden", "No item
    yet") for ~1.5 s.
  - F/X before any `itemkey` has arrived: ignored, HUD shows "No item yet".
- **Bar widget tooltip**: append " ♥" when the current item is a favorite.
- **Lock screen**: unchanged (no HUD, no input).

## Error handling

| Situation | Behavior |
|---|---|
| `library.json` missing | Empty lists; created on first F/X |
| `library.json` corrupt | Plugin: one notification, back up as `library.json.bad-<time>` on next write. saverd: `warn library-invalid`, empty lists |
| Favorites-only with no playable favorites | Plays all; `warn no-favorites`; one notification per load |
| Everything hidden | Existing "nothing playable" state (error icon + notification); README documents `unhide-all` |
| F/X before an item is known | Ignored; HUD "No item yet" |
| `SIGHUP` during a transition | Reload now; current-item change after the transition |
| Favorite key for a deleted preset | Kept in file; not playable; not counted as playable |
| saverd not running when F/X pressed | Lists still updated on disk; applied on next start |

## Testing

- **saverd unit (Catch2)**: key generation (bundled vs user shaders, nested
  preset dirs, unusual characters); library parsing (valid, missing,
  invalid JSON, wrong shape, unknown keys, key in both lists); pool for
  `all` / `favorites` with hidden, empty-favorites fallback, all-hidden;
  history (bounded at 20, previous skips removed items, previous at start is
  a no-op); new-session advance (9 s gap no advance, 11 s gap advance);
  `SIGHUP` reload hiding the current item.
- **Integration (Python, extends `stream_client.py`)**: `itemkey` lines
  follow `item` lines; `SIGHUP` with a library hiding the current item
  switches item; `SIGUSR2` returns to the previous key; `--play favorites`
  with an empty favorites list prints `warn no-favorites`.
- **Plugin (manual, live Noctalia)**: audition loop (F, X, ←, →, Esc) with
  HUD updates and `library.json` contents checked; corrupt-file path;
  `play = favorites` restart; one lock-screen check with the human present.
- **Operational rule**: never edit the human's Noctalia idle configuration
  while the session is locked or a screen-off behavior is active.

## Out of scope

- A browsing/unhide UI (use `unhide-all` or edit `library.json`).
- Favoriting from the lock screen (it owns all input).
- Weighted rotation (favorites shown more often).
- Syncing favorites across machines.
