--!nonstrict
-- Full-screen preview overlay, shown by the service, doubling as an audition mode:
-- once the stream has been clicked it takes keys (F favorite, X hide, arrows move
-- through items, Esc closes) and shows a small HUD that fades when idle. The layer
-- script is recreated on every show, so each open starts unfocused.

local config = require("./lib/config.luau")

local IDLE_MS = 3000
local FADE_MS = 500
local FLASH_MS = 1500
local REPEAT_MS = 300
local NAME_MAX_WIDTH = 640
local HUD_HEIGHT = 120
local HUD_MARGIN = 28

-- Dismissal stays local so a missing service can never leave the overlay stuck;
-- the state key tells the service and the tile the preview is gone.
local function hide()
  noctalia.state.set("saver.preview", false)
  noctalia.layer.hide("preview")
end

local width, height = 3840, 2160
local name = layer.outputName()
for _, output in ipairs(noctalia.outputs()) do
  if output.name == name then
    width, height = output.width, output.height
    break
  end
end

local item = noctalia.state.get("saver.item")
local flash = nil
local focused = false
local lastActivity = noctalia.nowMs()
local shownOpacity = nil
local shownFlash = false
local lastSent = {}

local pending = noctalia.state.get("saver.flash")
local lastFlash = type(pending) == "table" and pending.n or nil

local function flashActive(now)
  return flash ~= nil and now - flash.at < FLASH_MS
end

local function hudOpacity(now)
  if not focused or flashActive(now) then
    return 1
  end
  local idle = now - lastActivity
  if idle <= IDLE_MS then
    return 1
  end
  return math.max(0, 1 - (idle - IDLE_MS) / FADE_MS)
end

local render

local function touch()
  lastActivity = noctalia.nowMs()
  layer.setNeedsFrameTick(true)
  render()
end

function render()
  local now = noctalia.nowMs()
  local opacity = hudOpacity(now)
  shownOpacity = opacity
  shownFlash = flashActive(now)

  local title = noctalia.tr("hud.starting")
  local kind = ""
  local favorite = false
  if type(item) == "table" and type(item.name) == "string" and item.name ~= "" then
    title = item.name
    kind = noctalia.tr("hud.kind." .. tostring(item.kind))
    favorite = item.favorite == true
  elseif type(item) == "table" then
    title = noctalia.tr("flash.no_item") -- cleared by the service: nothing is playing
  end

  local bottom
  if flashActive(now) then
    bottom = flash.text
  elseif focused then
    bottom = noctalia.tr("hud.hint")
  else
    bottom = noctalia.tr("hud.focus")
  end

  local detail = { ui.label({ text = kind, fontSize = 15, color = "#ffffffc0" }) }
  if favorite then
    table.insert(detail, ui.label({ text = "♥", fontSize = 15, color = "#ff6b8b" }))
  end

  local hud = ui.column({
    height = HUD_HEIGHT,
    fill = "#000000a0",
    radius = 12,
    paddingH = 18,
    paddingV = 12,
    gap = 4,
    justify = "center",
  }, {
    ui.label({
      text = title,
      fontSize = 22,
      fontWeight = "bold",
      color = "#ffffff",
      maxWidth = math.min(width * 0.4, NAME_MAX_WIDTH),
      maxLines = 1,
    }),
    ui.row({ gap = 8, align = "center" }, detail),
    ui.label({ text = bottom, fontSize = 15, color = focused and "#ffffffc0" or "#ffffff" }),
  })

  layer.render(ui.column({ fill = "#000000", flexGrow = 1 }, {
    ui.pixelStream({
      key = "saver",
      path = config.socketPath(),
      width = width,
      height = height,
      fit = "cover",
      onPointerDown = onFocusClick,
      onKeyEvent = onKey,
      onTextInput = onText,
    }),
    -- Zero-height strip at the bottom edge; the HUD paints up over the stream.
    ui.column({
      key = "hud",
      height = 0,
      align = "start",
      paddingH = HUD_MARGIN,
      opacity = opacity,
      translateY = -(HUD_HEIGHT + HUD_MARGIN),
    }, { hud }),
  }))
end

function onFocusClick()
  focused = true
  touch()
end

-- Held keys repeat; a command is accepted at most once per REPEAT_MS per op.
local function send(op)
  local now = noctalia.nowMs()
  if lastSent[op] ~= nil and now - lastSent[op] < REPEAT_MS then
    return
  end
  lastSent[op] = now
  touch()
  config.sendCommand(op)
end

function onText(text)
  local key = string.lower(tostring(text))
  if key == "f" then
    send("favorite")
  elseif key == "x" then
    send("hide")
  else
    touch()
  end
end

function onKey(chord, pressed)
  if not (pressed == true or pressed == "true") then
    return
  end
  if chord == "Escape" then
    hide()
  elseif chord == "Right" then
    send("next")
  elseif chord == "Left" then
    send("prev")
  else
    touch()
  end
end

function onFrameTick(_delta)
  local now = noctalia.nowMs()
  local opacity = hudOpacity(now)
  local active = flashActive(now)
  if opacity ~= shownOpacity or active ~= shownFlash then
    render()
  end
  if not active and (not focused or opacity <= 0) then
    layer.setNeedsFrameTick(false)
  end
end

noctalia.state.watch("saver.item", function(value)
  item = value
  touch()
end)

noctalia.state.watch("saver.flash", function(value)
  if type(value) ~= "table" or value.n == lastFlash then
    return
  end
  lastFlash = value.n
  flash = { text = tostring(value.text), at = noctalia.nowMs() }
  touch()
end)

touch()
