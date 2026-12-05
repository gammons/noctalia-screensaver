--!nonstrict
-- Supervises noctalia-saverd: launches it, relays status lines, restarts it with
-- backoff when it dies, and answers `noctalia msg plugin ...:daemon` commands.

local config = require("./lib/config.luau")

local TITLE = noctalia.tr("notify.title")
local UPDATE_MS = 2000
local START_GRACE_MS = 3000
local STALE_WAIT_MS = 1000
local CRASH_WINDOW_MS = 120000
local MAX_CRASHES = 5
local BACKOFF_SEC = { 1, 2, 4, 8, 16, 30 }
local SETTING_KEYS = {
  "mode", "preset_dir", "shader_dir", "preset_duration", "shuffle",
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

local function onLine(line)
  local status = config.parseStatus(line)
  if status == nil then
    noctalia.log("saverd: " .. line)
    return
  end
  if status.kind == "item" then
    noctalia.state.set("saver.item", status.rest or "")
  elseif status.kind == "warn" then
    if status.code == "no-presets" then
      warnOnce(status.code, "notify.no_presets")
    elseif status.code == "no-projectm" then
      warnOnce(status.code, "notify.no_projectm")
    elseif status.code == "pipewire-unavailable" then
      warnOnce(status.code, "notify.pipewire_unavailable")
    else
      noctalia.log("saverd: " .. line)
    end
  elseif status.kind == "fatal" then
    noctalia.log("saverd: " .. line)
    if fatal then
      return
    end
    local key = ({ gpu = "notify.fatal_gpu", args = "notify.fatal_args", socket = "notify.fatal_socket" })[status.code]
    if key ~= nil then
      fatal = true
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
  if not noctalia.runStream("exec " .. table.concat(quoted, " "), onLine) then
    fatal = true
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
    noctalia.notifyError(TITLE, noctalia.tr("notify.crash_loop"))
    return
  end
  local delay = BACKOFF_SEC[math.min(#crashes, #BACKOFF_SEC)]
  noctalia.log(`saverd exited unexpectedly; restarting in {delay} s`)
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
  if type(item) == "string" and item ~= "" then
    return item
  end
  local raw = noctalia.readFile(noctalia.pluginDataDir() .. "/current")
  if raw ~= nil then
    raw = noctalia.string.trim(raw)
    if raw ~= "" then
      return raw
    end
  end
  return nil
end

function onIpc(event, payload)
  if event == "next" then
    noctalia.runAsync({ "pkill", "-USR1", "-f", "noctalia-saverd.*" .. escapeRegex(socketPath) })
  elseif event == "info" then
    local item = currentItem()
    if item ~= nil then
      noctalia.notify(TITLE, noctalia.tr("notify.current_item", { item = item }))
    else
      noctalia.notify(TITLE, noctalia.tr("notify.unknown_item"))
    end
  elseif event == "preview" then
    if payload == "show" then
      noctalia.layer.show("preview")
    elseif payload == "hide" then
      noctalia.layer.hide("preview")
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
  for _, b in ipairs(screenOff) do
    if (tonumber(b.locked_timeout) or 0) == 0 then
      local t = tonumber(b.timeout) or 0
      if lockTimeout ~= nil and t < lockTimeout then
        table.insert(messages, noctalia.tr("notify.idle_order", { screen_off = tostring(t), lock = tostring(lockTimeout) }))
      else
        table.insert(messages, noctalia.tr("notify.idle_screen_off"))
      end
      break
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
  noctalia.notifyError(TITLE, noctalia.tr("notify.missing_binary"))
else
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
