#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace picoloco::core {

// Fixed-capacity credential holder (AD-6). It deliberately has no formatter,
// stream operator or serializer; expose() is the only way to read the bytes.
template <std::size_t N>
class Secret {
 public:
  static constexpr std::size_t kCapacity = N;

  constexpr Secret() = default;

  // Rejects values longer than N and leaves the secret empty.
  [[nodiscard]] constexpr bool assign(std::string_view value) {
    clear();
    if (value.size() > N) {
      return false;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
      bytes_[i] = value[i];
    }
    length_ = value.size();
    return true;
  }

  constexpr std::string_view expose() const { return std::string_view(bytes_.data(), length_); }

  // Exact byte equality, so callers can compare without reading the bytes.
  [[nodiscard]] constexpr bool matches(std::string_view value) const {
    if (value.size() != length_) {
      return false;
    }
    for (std::size_t i = 0; i < length_; ++i) {
      if (bytes_[i] != value[i]) {
        return false;
      }
    }
    return true;
  }

  constexpr bool empty() const { return length_ == 0; }

 private:
  constexpr void clear() {
    bytes_.fill('\0');
    length_ = 0;
  }

  std::array<char, N> bytes_{};
  std::size_t length_ = 0;
};

}  // namespace picoloco::core
