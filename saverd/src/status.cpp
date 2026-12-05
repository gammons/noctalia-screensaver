#include "status.hpp"

#include <cstdio>
#include <mutex>
#include <utility>

namespace {

std::mutex gMutex;
std::function<void(std::string_view)> gSink;

} // namespace

namespace status {

void line(std::string_view text) {
  std::lock_guard<std::mutex> lock(gMutex);
  if (gSink) {
    gSink(text);
    return;
  }
  std::fwrite(text.data(), 1, text.size(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

void diag(std::string_view text) {
  std::lock_guard<std::mutex> lock(gMutex);
  if (gSink) return;
  std::fwrite(text.data(), 1, text.size(), stderr);
  std::fputc('\n', stderr);
}

void setSinkForTesting(std::function<void(std::string_view)> sink) {
  std::lock_guard<std::mutex> lock(gMutex);
  gSink = std::move(sink);
}

} // namespace status
