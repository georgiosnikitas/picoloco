#pragma once

#include <string_view>

#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "ports/clock.hpp"
#include "ports/log.hpp"

namespace picoloco::adapters::platform {

// The firmware's log (AD-12). Every build keeps each message but a debug one
// in the RAM log with the clock's milliseconds, for GET /api/diag. With
// `echo`, which main.cpp turns on only in a Debug build, it also prints every
// message, debug included, on stdout (USB stdio on the Pico) as
// "picoloco: <message>\n"; without it, it prints nothing. Mongoose's own log
// never comes here.
class UsbLog final : public ports::Log {
 public:
  UsbLog(core::LogRing& ring, const ports::Clock& clock, bool echo);
  UsbLog(const UsbLog&) = delete;
  UsbLog& operator=(const UsbLog&) = delete;

  void write(core::LogLevel level, std::string_view message) override;

 private:
  core::LogRing& ring_;
  const ports::Clock& clock_;
  bool echo_;
};

}  // namespace picoloco::adapters::platform
