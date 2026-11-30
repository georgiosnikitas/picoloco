#pragma once

#include <cstdint>

#include "mongoose.h"
#include "ports/clock.hpp"

namespace picoloco::adapters::platform {

// ports::Clock backed by Mongoose's monotonic mg_millis().
class MongooseClock final : public ports::Clock {
 public:
  std::uint64_t now_ms() const override { return mg_millis(); }
};

}  // namespace picoloco::adapters::platform
