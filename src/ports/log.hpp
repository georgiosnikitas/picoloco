#pragma once

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <string_view>

#include "core/log_level.hpp"

namespace picoloco::ports {

// The firmware's one log (AD-12). Its messages are fixed lines of plain text
// that never hold a credential, a token, the client ID, a header or a body.
class Log {
 public:
  virtual ~Log() = default;

  // Logs `message`, of at most core::kMaxLogMessageBytes bytes, without the
  // "picoloco: " prefix or a newline.
  virtual void write(core::LogLevel level, std::string_view message) = 0;

  // Formats the message with std::vsnprintf into 128 bytes and writes it,
  // cut to core::kMaxLogMessageBytes; a format that fails writes nothing.
  [[gnu::format(printf, 3, 4)]] void writef(core::LogLevel level, const char* format, ...) {
    std::array<char, core::kMaxLogMessageBytes + 1> text{};
    va_list args;
    va_start(args, format);
    const int length = std::vsnprintf(text.data(), text.size(), format, args);
    va_end(args);
    if (length < 0) {
      return;
    }
    write(level, std::string_view(text.data(), std::min(static_cast<std::size_t>(length),
                                                        core::kMaxLogMessageBytes)));
  }

 protected:
  Log() = default;
  Log(const Log&) = default;
  Log& operator=(const Log&) = default;
};

}  // namespace picoloco::ports
