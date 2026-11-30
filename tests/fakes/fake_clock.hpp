#pragma once

#include <cstdint>

#include "ports/clock.hpp"

namespace picoloco::tests {

class FakeClock final : public ports::Clock {
 public:
  std::uint64_t now_ms() const override { return now_ms_; }

  void set(std::uint64_t now_ms) { now_ms_ = now_ms; }

 private:
  std::uint64_t now_ms_ = 0;
};

}  // namespace picoloco::tests
