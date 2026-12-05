#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace picoloco::core {

// Fixed-capacity text (AD-10): at most N bytes, always NUL-terminated, and
// never allocated. A value that does not fit is cut at a UTF-8 character
// boundary, so a cut never leaves part of a multibyte sequence behind.
template <std::size_t N>
class FixedString {
 public:
  static constexpr std::size_t kCapacity = N;

  constexpr FixedString() = default;

  // Replaces the text. True when all of `text` fit.
  constexpr bool assign(std::string_view text) {
    clear();
    return append(text);
  }

  // Adds `text` at the end. True when all of it fit; otherwise only the
  // longest prefix that fits and ends on a character boundary is added.
  constexpr bool append(std::string_view text) {
    const std::size_t room = N - length_;
    const bool fits = text.size() <= room;
    const std::size_t count = fits ? text.size() : boundary_before(text, room);
    for (std::size_t i = 0; i < count; ++i) {
      bytes_[length_ + i] = text[i];
    }
    length_ += count;
    bytes_[length_] = '\0';
    return fits;
  }

  constexpr void clear() {
    bytes_.fill('\0');
    length_ = 0;
  }

  constexpr std::string_view view() const { return std::string_view(bytes_.data(), length_); }
  constexpr const char* c_str() const { return bytes_.data(); }
  constexpr std::size_t size() const { return length_; }
  constexpr bool empty() const { return length_ == 0; }

  friend constexpr bool operator==(const FixedString& a, const FixedString& b) {
    return a.view() == b.view();
  }
  friend constexpr bool operator==(const FixedString& a, std::string_view b) {
    return a.view() == b;
  }

 private:
  // A UTF-8 sequence has at most three continuation bytes.
  static constexpr std::size_t kMaxContinuationBytes = 3;

  static constexpr bool is_continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
  }

  // The largest length up to `limit` (< text.size()) whose cut does not
  // split a sequence: a cut in front of a continuation byte moves back to
  // that sequence's first byte.
  static constexpr std::size_t boundary_before(std::string_view text, std::size_t limit) {
    std::size_t cut = limit;
    for (std::size_t i = 0; i < kMaxContinuationBytes && cut > 0 && is_continuation(text[cut]);
         ++i) {
      --cut;
    }
    return cut;
  }

  std::array<char, N + 1> bytes_{};
  std::size_t length_ = 0;
};

}  // namespace picoloco::core
