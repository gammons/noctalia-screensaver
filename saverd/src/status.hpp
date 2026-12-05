#pragma once

#include <functional>
#include <string_view>

// Status lines the Noctalia plugin parses from stdout (formats in the plugin contract).
namespace status {

// Writes `text` + '\n' to stdout and flushes (or hands it to the test sink).
void line(std::string_view text);

// Human-readable detail for logs: stderr + '\n' (dropped while a test sink is set).
void diag(std::string_view text);

// Redirects lines to `sink`; an empty function restores the stdout default.
void setSinkForTesting(std::function<void(std::string_view)> sink);

} // namespace status
