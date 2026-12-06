--!nonstrict
-- Helpers shared by the entries: paths, saverd argv, shell quoting, status parsing,
-- and the command/health conventions of the shared state.

local library = require("./library.luau")

local M = {}

local PALETTE_ROLES = { "primary", "secondary", "tertiary", "surface" }
local PALETTE_FALLBACK = { "#7aa2f7", "#bb9af7", "#7dcfff", "#1a1b26" }
local HOME_BINARY = "~/.local/bin/noctalia-saverd"

function M.socketPath()
  return noctalia.pluginDataDir() .. "/saver.sock"
end

function M.resolveBinary(saverdPath)
  local candidate = saverdPath
  if candidate == nil or candidate == "" then
    candidate = "noctalia-saverd"
  end
  if candidate:sub(1, 1) == "~" then
    candidate = noctalia.expandPath(candidate)
  end
  if noctalia.commandExists(candidate) then
    return candidate
  end
  local home = noctalia.expandPath(HOME_BINARY)
  if noctalia.fileExists(home) then
    return home
  end
  return nil
end

function M.paletteArg()
  local parts = {}
  for i, role in ipairs(PALETTE_ROLES) do
    local color = noctalia.getColor(role)
    if type(color) ~= "string" or not color:match("^#%x%x%x%x%x%x$") then
      color = PALETTE_FALLBACK[i]
    end
    parts[i] = color:lower()
  end
  return table.concat(parts, ",")
end

-- Entries other than the service ask it to act through the saver.cmd state key;
-- n makes every command a distinct value so repeated ops still notify watchers.
function M.sendCommand(op)
  noctalia.state.set("saver.cmd", { op = op, n = noctalia.nowMs() })
end

function M.isProblem(health)
  return health ~= nil and health ~= "ok" and health ~= "starting"
end

function M.shellQuote(s)
  return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

function M.buildArgv(binary, cfg, palette)
  local argv = {
    binary,
    "--mode", tostring(cfg.mode),
    "--preset-dir", tostring(cfg.preset_dir),
  }
  if cfg.shader_dir ~= nil and cfg.shader_dir ~= "" then
    table.insert(argv, "--shader-dir")
    table.insert(argv, tostring(cfg.shader_dir))
  end
  local extra = {
    "--duration", tostring(math.floor(cfg.preset_duration)),
    "--shuffle", cfg.shuffle and "1" or "0",
    "--size", tostring(cfg.render_resolution),
    "--max-fps", tostring(math.floor(cfg.max_fps)),
    "--max-brightness", (string.format("%.2f", cfg.max_brightness):gsub("0+$", ""):gsub("%.$", "")),
    "--audio", tostring(cfg.audio),
    "--play", tostring(cfg.play),
    "--library", library.path(),
    "--socket", M.socketPath(),
  }
  for _, v in ipairs(extra) do
    table.insert(argv, v)
  end
  if palette ~= nil then
    table.insert(argv, "--palette")
    table.insert(argv, palette)
  end
  return argv
end

local STATUS_KINDS = { ready = true, item = true, itemkey = true, warn = true, fatal = true }

-- "<kind> <code> <rest...>": code is the second token (WxH for ready, the item
-- type for item, the warn/fatal code), rest is everything after it. An itemkey
-- line carries the key verbatim in rest (keys may contain spaces).
function M.parseStatus(line)
  if type(line) ~= "string" then
    return nil
  end
  local key = line:match("^itemkey (.+)$")
  if key ~= nil then
    return { kind = "itemkey", rest = key }
  end
  local kind, code, rest = line:match("^(%a+)%s+(%S+)%s*(.-)%s*$")
  if kind == nil then
    kind = line:match("^(%a+)%s*$")
    if kind == nil or not STATUS_KINDS[kind] then
      return nil
    end
    return { kind = kind }
  end
  if not STATUS_KINDS[kind] then
    return nil
  end
  if rest == "" then
    rest = nil
  end
  return { kind = kind, code = code, rest = rest }
end

return M
