#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

struct Rgb {
  float r, g, b;
};

enum class Mode { Milkdrop, Shaders, Mixed };
enum class AudioMode { System, Synthetic, Off };
enum class PlayMode { All, Favorites };

struct Options {
  Mode mode = Mode::Mixed;
  std::string presetDir, shaderDir, bundledShaderDir = SAVERD_SHADER_DIR, socketPath, only, libraryPath;
  int durationSec = 60;
  bool shuffle = true;
  int width = 1920, height = 1080, maxFps = 60;
  float maxBrightness = 0.8f;
  AudioMode audio = AudioMode::System;
  std::array<Rgb, 4> palette = {{
      {0x7a / 255.0f, 0xa2 / 255.0f, 0xf7 / 255.0f},
      {0xbb / 255.0f, 0x9a / 255.0f, 0xf7 / 255.0f},
      {0x7d / 255.0f, 0xcf / 255.0f, 0xff / 255.0f},
      {0x1a / 255.0f, 0x1b / 255.0f, 0x26 / 255.0f},
  }};
  int dumpFrames = 0;
  std::string dumpDir;
  uint32_t seed = 0; // 0 -> random
  PlayMode play = PlayMode::All;
};

struct ParseResult {
  std::optional<Options> options;
  std::string error;
};

// args excludes argv[0].
ParseResult parseArgs(std::span<const std::string_view> args);
