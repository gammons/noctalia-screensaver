--!nonstrict
-- Supervises noctalia-saverd: launches it, relays status lines, restarts it with
-- backoff when it dies, and answers `noctalia msg plugin ...:daemon` commands.

local config = require("./lib/config.luau")
local library = require("./lib/library.luau")

local TITLE = noctalia.tr("notify.title")
local UPDATE_MS = 2000
local START_GRACE_MS = 3000
local STALE_WAIT_MS = 1000
local CRASH_WINDOW_MS = 120000
local MAX_CRASHES = 5
local BACKOFF_SEC = { 1, 2, 4, 8, 16, 30 }
local SETTING_KEYS = {
  "mode", "play", "preset_dir", "shader_dir", "preset_duration", "shuffle",
  "render_resolution", "max_fps", "max_brightness", "audio", "use_theme_colors",
  "saverd_path",
}

local cfg = {}
for _, key in ipairs(SETTING_KEYS) do
  cfg[key] = noctalia.getConfig(key)
end

-- Reading the theme makes Noctalia reload this script on a theme change, which
-- restarts saverd with the new palette.
noctalia.getSetting("theme")

local socketPath = config.socketPath()
local binary = nil
local fatal = false
local gaveUp = false
local checking = false
local booting = false
local startingUntil = 0
local restartAt = nil
local crashes = {}
local warned = {}
local emptyReported = false -- "item-failed all" seen since the last item line or launch

local function nowMs()
  return noctalia.nowMs()
end

local function warnOnce(code, key, subst)
  if warned[code] then
    return
  end
  warned[code] = true
  noctalia.notify(TITLE, noctalia.tr(key, subst))
end

local migrated, migrateError = library.migrate()
if migrated ~= nil then
  noctalia.log(migrated)
elseif migrateError ~= nil then
  noctalia.log("library migration: " .. migrateError)
end

local lib, libraryError = library.load()
local currentKind = nil
local currentName = nil
local currentKey = nil
local badKeysLogged = {}

-- The item survives a service reload through the shared state.
local previousItem = noctalia.state.get("saver.item")
if type(previousItem) == "table" and type(previousItem.key) == "string" and previousItem.key ~= "" then
  currentKind = previousItem.kind
  currentName = previousItem.name
  currentKey = previousItem.key
end

local function publishLibrary()
  local favorites, hidden = library.counts(lib)
  noctalia.state.set("saver.library", { favorites = favorites, hidden = hidden })
end

local function publishItem()
  if currentName == nil then
    return
  end
  noctalia.state.set("saver.item", {
    kind = currentKind,
    name = currentName,
    key = currentKey or "",
    favorite = currentKey ~= nil and library.isFavorite(lib, currentKey),
  })
end

-- Nothing is playing (every item failed): publish an empty item so the HUD and
-- widget stop showing the last one and favorite/hide have nothing to act on.
local function clearItem()
  currentKind = nil
  currentName = nil
  currentKey = nil
  noctalia.state.set("saver.item", { kind = "", name = "", key = "", favorite = false })
end

local function flash(key)
  noctalia.state.set("saver.flash", { text = noctalia.tr(key), n = nowMs() })
end

publishLibrary()
if libraryError ~= nil then
  noctalia.log("library: " .. libraryError)
  noctalia.notifyError(TITLE, noctalia.tr("notify.library_invalid", { detail = libraryError }))
end

local health = nil

local function setHealth(value, detailKey, subst)
  if value == health and detailKey == nil then
    return
  end
  health = value
  local detail = detailKey ~= nil and noctalia.tr(detailKey, subst) or ""
  -- Watchers see the keys change one at a time; publish the detail first when a
  -- problem starts and last when it ends so they never show a problem without it.
  if config.isProblem(value) then
    noctalia.state.set("saver.healthDetail", detail)
    noctalia.state.set("saver.health", value)
  else
    noctalia.state.set("saver.health", value)
    noctalia.state.set("saver.healthDetail", detail)
  end
end

local function onLine(line)
  local status = config.parseStatus(line)
  if status == nil then
    noctalia.log("saverd: " .. line)
    return
  end
  if status.kind == "ready" or status.kind == "item" then
    if not fatal and not gaveUp then
      setHealth("ok")
    end
  end
  if status.kind == "item" then
    -- An item playing again ends an empty period (setHealth("ok") above), so the
    -- next one is reported too.
    emptyReported = false
    -- saverd prints the item's key on the next line; publish once it arrives.
    currentKind = status.code
    currentName = status.rest or ""
    currentKey = nil
  elseif status.kind == "itemkey" then
    if status.rest ~= nil and currentName ~= nil then
      currentKey = status.rest
      publishItem()
    end
  elseif status.kind == "warn" then
    noctalia.log("saverd: " .. line)
    if status.code == "no-favorites" then
      warnOnce(status.code, "notify.no_favorites")
    elseif status.code == "no-presets" then
      warnOnce(status.code, "notify.no_presets")
    elseif status.code == "no-projectm" then
      warnOnce(status.code, "notify.no_projectm")
    elseif status.code == "pipewire-unavailable" then
      warnOnce(status.code, "notify.pipewire_unavailable")
    elseif status.code == "item-failed" and status.rest == "all" then
      -- Every item failed: saverd keeps running but shows black, so surface it.
      clearItem()
      if not fatal and not gaveUp and not emptyReported then
        emptyReported = true
        setHealth("empty", "health.empty")
        noctalia.notifyError(TITLE, noctalia.tr("notify.item_failed_all"))
      end
    end
  elseif status.kind == "fatal" then
    noctalia.log("saverd: " .. line)
    if fatal then
      return
    end
    local key = ({ gpu = "notify.fatal_gpu", args = "notify.fatal_args", socket = "notify.fatal_socket" })[status.code]
    if key ~= nil then
      fatal = true
      setHealth("fatal", "health.fatal_" .. status.code)
      noctalia.notifyError(TITLE, noctalia.tr(key, { detail = status.rest or "" }))
    end
  else
    noctalia.log("saverd: " .. line)
  end
end

local function launch()
  local palette = nil
  if cfg.use_theme_colors then
    palette = config.paletteArg()
  end
  local quoted = {}
  for i, arg in ipairs(config.buildArgv(binary, cfg, palette)) do
    quoted[i] = config.shellQuote(arg)
  end
  startingUntil = nowMs() + START_GRACE_MS
  emptyReported = false
  warned["no-favorites"] = nil
  setHealth("starting", "health.starting")
  if not noctalia.runStream("exec " .. table.concat(quoted, " "), onLine) then
    fatal = true
    setHealth("fatal", "health.start_failed")
    noctalia.notifyError(TITLE, noctalia.tr("notify.start_failed"))
  end
end

local function onCrash()
  local now = nowMs()
  table.insert(crashes, now)
  while #crashes > 0 and now - crashes[1] > CRASH_WINDOW_MS do
    table.remove(crashes, 1)
  end
  if #crashes >= MAX_CRASHES then
    gaveUp = true
    setHealth("crashloop", "health.crashloop")
    noctalia.notifyError(TITLE, noctalia.tr("notify.crash_loop"))
    return
  end
  local delay = BACKOFF_SEC[math.min(#crashes, #BACKOFF_SEC)]
  noctalia.log(`saverd exited unexpectedly; restarting in {delay} s`)
  setHealth("starting", "health.restarting")
  restartAt = now + delay * 1000
end

function update()
  if binary == nil or fatal or gaveUp or checking or booting then
    return
  end
  local now = nowMs()
  if restartAt ~= nil then
    if now >= restartAt then
      restartAt = nil
      launch()
    end
    return
  end
  if now < startingUntil then
    return
  end
  checking = true
  local accepted = noctalia.processMatches(function(matched)
    checking = false
    if not matched and not fatal and not gaveUp and restartAt == nil then
      onCrash()
    end
  end, "noctalia-saverd", socketPath)
  if not accepted then
    checking = false
  end
end

local function escapeRegex(s)
  return (s:gsub("[%.%[%]%(%)%*%+%?%{%}%|%^%$\\]", "\\%0"))
end

local function currentItem()
  local item = noctalia.state.get("saver.item")
  if type(item) == "table" and type(item.name) == "string" and item.name ~= "" then
    return item.name
  end
  if type(item) == "table" then
    return nil -- cleared: nothing is playing, and the file still names the last item
  end
  -- The file holds the name on its first line and the library key on the second.
  local raw = noctalia.readFile(noctalia.pluginDataDir() .. "/current")
  if raw ~= nil then
    raw = noctalia.string.trim((raw:match("^[^\n]*")))
    if raw ~= "" then
      return raw
    end
  end
  return nil
end

local previewShown = noctalia.state.get("saver.preview") == true

local function showPreview()
  previewShown = true
  noctalia.state.set("saver.preview", true)
  noctalia.layer.show("preview")
end

local function hidePreview()
  previewShown = false
  noctalia.state.set("saver.preview", false)
  noctalia.layer.hide("preview")
end

local function signalSaver(signal)
  noctalia.runAsync({ "pkill", "-" .. signal, "-f", "noctalia-saverd.*" .. escapeRegex(socketPath) })
end

local function nextItem()
  signalSaver("USR1")
end

-- Writes the library and tells saverd to reload it. The change applies on the
-- next start when saverd is not running.
local function commitLibrary()
  local ok, err = library.save(lib)
  publishLibrary()
  publishItem()
  if not ok then
    noctalia.log("library: " .. tostring(err))
    noctalia.notifyError(TITLE, noctalia.tr("notify.library_save_failed", { detail = tostring(err) }))
    flash("flash.save_failed")
    return false
  end
  signalSaver("HUP")
  return true
end

-- The current key, or nil after flashing why the command cannot act on it.
local function actionableKey(badUtf8Message)
  if currentKey == nil then
    flash("flash.no_item")
    return nil
  end
  if utf8.len(currentKey) == nil then
    if not badKeysLogged[currentKey] then
      badKeysLogged[currentKey] = true
      noctalia.log("library: item key is not valid UTF-8, not stored: " .. currentKey)
    end
    flash(badUtf8Message)
    return nil
  end
  return currentKey
end

local function favoriteItem()
  local key = actionableKey("flash.bad_utf8_favorite")
  if key == nil then
    return
  end
  local favorite = library.toggleFavorite(lib, key)
  if commitLibrary() then
    flash(favorite and "flash.favorited" or "flash.unfavorited")
  end
end

local function hideItem()
  local key = actionableKey("flash.bad_utf8_hide")
  if key == nil then
    return
  end
  library.hide(lib, key)
  if commitLibrary() then
    flash("flash.hidden")
  end
end

local function unhideAll()
  local _, hidden = library.counts(lib)
  if hidden == 0 then
    noctalia.notify(TITLE, noctalia.tr("notify.unhidden_none"))
    return
  end
  library.unhideAll(lib)
  if commitLibrary() then
    noctalia.notify(TITLE, noctalia.trp("notify.unhidden", hidden))
    -- Everything was hidden, so health is "empty"; saverd announces the next item
    -- once it renders again, but until then the widget and tile should not stay red.
    if health == "empty" then
      emptyReported = false
      setHealth("starting", "health.starting")
    end
  end
end

-- The preview layer reports its own dismissal (Escape) through this key.
noctalia.state.watch("saver.preview", function(value)
  previewShown = value == true
end)

local function runCommand(op)
  if op == "preview-show" then
    showPreview()
  elseif op == "preview-hide" then
    hidePreview()
  elseif op == "preview-toggle" then
    if previewShown then
      hidePreview()
    else
      showPreview()
    end
  elseif op == "next" then
    nextItem()
  elseif op == "prev" then
    signalSaver("USR2")
  elseif op == "favorite" then
    favoriteItem()
  elseif op == "hide" then
    hideItem()
  elseif op == "unhide-all" then
    unhideAll()
  end
end

-- Commands from the bar widget and the control-center tile. A command already in
-- the channel when the service (re)loads was handled by the previous instance.
local lastCommand = nil
local pending = noctalia.state.get("saver.cmd")
if type(pending) == "table" then
  lastCommand = pending.n
end
noctalia.state.watch("saver.cmd", function(cmd)
  if type(cmd) ~= "table" or cmd.n == lastCommand then
    return
  end
  lastCommand = cmd.n
  runCommand(cmd.op)
end)

function onIpc(event, payload)
  if event == "next" or event == "prev" or event == "favorite" or event == "hide" or event == "unhide-all" then
    runCommand(event)
  elseif event == "info" then
    local item = currentItem()
    if item ~= nil then
      noctalia.notify(TITLE, noctalia.tr("notify.current_item", { item = item }))
    else
      noctalia.notify(TITLE, noctalia.tr("notify.unknown_item"))
    end
  elseif event == "preview" then
    if payload == "show" then
      showPreview()
    elseif payload == "hide" then
      hidePreview()
    end
  end
end

local function checkIdleSetup()
  if noctalia.state.get("idle.checked") then
    return
  end
  noctalia.state.set("idle.checked", true)

  local behaviors = noctalia.getSetting("idle.behavior")
  local lockTimeout = nil
  local hasLock = false
  local screenOff = {}
  if type(behaviors) == "table" then
    for _, b in pairs(behaviors) do
      if type(b) == "table" and b.enabled ~= false then
        if b.action == "lock" or b.action == "lock_and_suspend" then
          hasLock = true
          local t = tonumber(b.timeout) or 0
          if t > 0 and (lockTimeout == nil or t < lockTimeout) then
            lockTimeout = t
          end
        elseif b.action == "screen_off" then
          table.insert(screenOff, b)
        end
      end
    end
  end

  local messages = {}
  if not hasLock then
    table.insert(messages, noctalia.tr("notify.idle_no_lock"))
  end
  -- A screen-off with no locked_timeout uses its plain timeout while locked, so
  -- its effective locked timeout is `timeout`; with one, it is `locked_timeout`.
  local warnedNoLocked = false
  for _, b in ipairs(screenOff) do
    local locked = tonumber(b.locked_timeout) or 0
    if locked == 0 then
      if not warnedNoLocked then
        warnedNoLocked = true
        local t = tonumber(b.timeout) or 0
        if lockTimeout ~= nil and t < lockTimeout then
          table.insert(messages, noctalia.tr("notify.idle_order", { screen_off = tostring(t), lock = tostring(lockTimeout) }))
        else
          table.insert(messages, noctalia.tr("notify.idle_screen_off"))
        end
      end
    elseif lockTimeout ~= nil and locked <= lockTimeout then
      table.insert(messages, noctalia.tr("notify.idle_locked_order", { locked = tostring(locked), lock = tostring(lockTimeout) }))
    end
  end
  if #messages > 0 then
    noctalia.notify(TITLE, table.concat(messages, "\n"))
  end
end

noctalia.setUpdateInterval(UPDATE_MS)
checkIdleSetup()

binary = config.resolveBinary(cfg.saverd_path)
if binary == nil then
  fatal = true
  setHealth("missing", "health.missing")
  noctalia.notifyError(TITLE, noctalia.tr("notify.missing_binary"))
else
  setHealth("starting", "health.starting")
  -- A reload can race the previous saverd's shutdown; if it is still alive, wait
  -- a moment instead of starting a second instance that would exit with code 4.
  booting = true
  local function begin(stalePresent)
    booting = false
    if stalePresent then
      restartAt = nowMs() + STALE_WAIT_MS
    else
      launch()
    end
  end
  if not noctalia.processMatches(begin, "noctalia-saverd", socketPath) then
    begin(false)
  end
end
