#include "adapters/platform/usb_log.hpp"

#include <cstdio>

namespace picoloco::adapters::platform {

UsbLog::UsbLog(core::LogRing& ring, const ports::Clock& clock, bool echo)
    : ring_(ring), clock_(clock), echo_(echo) {}

void UsbLog::write(core::LogLevel level, std::string_view message) {
  const std::string_view text = core::log_message(message);
  if (echo_) {
    std::printf("picoloco: %.*s\n", static_cast<int>(text.size()), text.data());
  }
  ring_.append(clock_.now_ms(), level, text);
}

}  // namespace picoloco::adapters::platform
