#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace picoloco::core {

// The levels of the firmware's one log (AD-12), most severe first. The RAM
// log keeps every level but kDebug; a Debug build also prints every level.
enum class LogLevel : std::uint8_t {
  kError,
  kWarn,
  kInfo,
  kDebug,
};

// The longest log message, without the "picoloco: " prefix or a newline.
inline constexpr std::size_t kMaxLogMessageBytes = 127;

constexpr std::string_view to_string(LogLevel level) {
  switch (level) {
    case LogLevel::kError:
      return "error";
    case LogLevel::kWarn:
      return "warn";
    case LogLevel::kInfo:
      return "info";
    case LogLevel::kDebug:
      return "debug";
  }
  return "";
}

namespace detail {

constexpr bool is_utf8_continuation(char c) {
  return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// The bytes of the UTF-8 sequence that `first` starts: 1 for ASCII, and for
// a byte that starts none.
constexpr std::size_t utf8_sequence_bytes(char first) {
  const auto byte = static_cast<unsigned char>(first);
  return byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 1;
}

}  // namespace detail

// What the log keeps and prints of `message`: at most its first
// kMaxLogMessageBytes bytes, without a last character they leave incomplete,
// so a cut, here or by a formatter before, never splits a UTF-8 sequence.
constexpr std::string_view log_message(std::string_view message) {
  std::size_t length = message.size() < kMaxLogMessageBytes ? message.size() : kMaxLogMessageBytes;
  // The last character's first byte: a character has at most three
  // continuation bytes.
  std::size_t start = length;
  for (int i = 0; i < 3 && start > 0 && detail::is_utf8_continuation(message[start - 1]); ++i) {
    --start;
  }
  if (start > 0 && detail::utf8_sequence_bytes(message[start - 1]) > length - start + 1) {
    length = start - 1;
  }
  return message.substr(0, length);
}

}  // namespace picoloco::core
