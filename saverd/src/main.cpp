#include <cstdio>
#include <string_view>
#include <vector>

#include "options.hpp"

int main(int argc, char** argv) {
  std::vector<std::string_view> args(argv + 1, argv + argc);
  ParseResult parsed = parseArgs(args);
  if (!parsed.options) {
    std::printf("fatal args %s\n", parsed.error.c_str());
    return 2;
  }
  return 0;
}
