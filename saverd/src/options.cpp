#include "options.hpp"

#include <charconv>
#include <cstdlib>
#include <limits>

namespace {

constexpr int kMaxDimension = 4096;
constexpr long kMaxPixels = 4194304;
constexpr int kMinFps = 1, kMaxFps = 240;
constexpr int kMinDurationSec = 5, kMaxDurationSec = 86400;
constexpr float kMinBrightness = 0.2f, kMaxBrightness = 1.0f;

template <typename T>
bool parseNumber(std::string_view s, T& out) {
  T v{};
  auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size()) return false;
  out = v;
  return true;
}

bool parseIntInRange(std::string_view s, int lo, int hi, int& out) {
  int v;
  if (!parseNumber(s, v) || v < lo || v > hi) return false;
  out = v;
  return true;
}

bool parseSize(std::string_view s, int& w, int& h) {
  size_t x = s.find('x');
  if (x == std::string_view::npos) return false;
  int pw, ph;
  if (!parseIntInRange(s.substr(0, x), 1, kMaxDimension, pw)) return false;
  if (!parseIntInRange(s.substr(x + 1), 1, kMaxDimension, ph)) return false;
  if (static_cast<long>(pw) * ph > kMaxPixels) return false;
  w = pw;
  h = ph;
  return true;
}

bool parseHexColor(std::string_view s, Rgb& out) {
  if (s.size() != 7 || s[0] != '#') return false;
  unsigned v = 0;
  auto [ptr, ec] = std::from_chars(s.data() + 1, s.data() + 7, v, 16);
  if (ec != std::errc{} || ptr != s.data() + 7) return false;
  out = {((v >> 16) & 0xff) / 255.0f, ((v >> 8) & 0xff) / 255.0f, (v & 0xff) / 255.0f};
  return true;
}

bool parsePalette(std::string_view s, std::array<Rgb, 4>& out) {
  std::array<Rgb, 4> result{};
  for (size_t i = 0; i < result.size(); ++i) {
    size_t comma = s.find(',');
    bool last = i == result.size() - 1;
    if (last != (comma == std::string_view::npos)) return false;
    if (!parseHexColor(s.substr(0, comma), result[i])) return false;
    if (!last) s.remove_prefix(comma + 1);
  }
  out = result;
  return true;
}

// Expands a leading "~/" using $HOME. Returns false if HOME is unavailable.
bool expandHome(std::string_view in, std::string& out) {
  if (!in.starts_with("~/")) {
    out = std::string(in);
    return true;
  }
  const char* home = std::getenv("HOME");
  if (!home || !*home) return false;
  out = std::string(home) + std::string(in.substr(1));
  return true;
}

} // namespace

ParseResult parseArgs(std::span<const std::string_view> args) {
  Options o;
  bool haveSocket = false;
  auto fail = [](std::string msg) { return ParseResult{std::nullopt, std::move(msg)}; };

  for (size_t i = 0; i < args.size(); ++i) {
    std::string_view flag = args[i];
    if (!flag.starts_with("--")) return fail("unexpected argument: " + std::string(flag));
    if (i + 1 >= args.size()) return fail("missing value for " + std::string(flag));
    std::string_view val = args[++i];
    auto bad = [&] { return fail("invalid value for " + std::string(flag) + ": " + std::string(val)); };

    if (flag == "--mode") {
      if (val == "milkdrop") o.mode = Mode::Milkdrop;
      else if (val == "shaders") o.mode = Mode::Shaders;
      else if (val == "mixed") o.mode = Mode::Mixed;
      else return bad();
    } else if (flag == "--audio") {
      if (val == "system") o.audio = AudioMode::System;
      else if (val == "synthetic") o.audio = AudioMode::Synthetic;
      else if (val == "off") o.audio = AudioMode::Off;
      else return bad();
    } else if (flag == "--play") {
      if (val == "all") o.play = PlayMode::All;
      else if (val == "favorites") o.play = PlayMode::Favorites;
      else return bad();
    } else if (flag == "--preset-dir" || flag == "--shader-dir" || flag == "--bundled-shader-dir" ||
               flag == "--socket" || flag == "--only" || flag == "--out" || flag == "--library") {
      std::string& dest = flag == "--preset-dir"           ? o.presetDir
                          : flag == "--shader-dir"         ? o.shaderDir
                          : flag == "--bundled-shader-dir" ? o.bundledShaderDir
                          : flag == "--socket"             ? o.socketPath
                          : flag == "--only"               ? o.only
                          : flag == "--library"            ? o.libraryPath
                                                           : o.dumpDir;
      if (!expandHome(val, dest)) return fail("cannot expand ~ in " + std::string(flag) + ": HOME is not set");
      if (flag == "--socket") haveSocket = !dest.empty();
    } else if (flag == "--duration") {
      if (!parseIntInRange(val, kMinDurationSec, kMaxDurationSec, o.durationSec)) return bad();
    } else if (flag == "--shuffle") {
      if (val == "0") o.shuffle = false;
      else if (val == "1") o.shuffle = true;
      else return bad();
    } else if (flag == "--size") {
      if (!parseSize(val, o.width, o.height)) return bad();
    } else if (flag == "--max-fps") {
      if (!parseIntInRange(val, kMinFps, kMaxFps, o.maxFps)) return bad();
    } else if (flag == "--max-brightness") {
      float b;
      if (!parseNumber(val, b) || !(b >= kMinBrightness && b <= kMaxBrightness)) return bad();
      o.maxBrightness = b;
    } else if (flag == "--palette") {
      if (!parsePalette(val, o.palette)) return bad();
    } else if (flag == "--dump-frames") {
      if (!parseIntInRange(val, 0, std::numeric_limits<int>::max(), o.dumpFrames)) return bad();
    } else if (flag == "--seed") {
      if (!parseNumber(val, o.seed)) return bad();
    } else {
      return fail("unknown flag: " + std::string(flag));
    }
  }

  if (o.dumpFrames > 0 && o.dumpDir.empty()) return fail("--dump-frames requires --out DIR");
  if (!haveSocket && o.dumpFrames <= 0) return fail("--socket is required (unless --dump-frames is used)");
  return ParseResult{std::move(o), {}};
}
