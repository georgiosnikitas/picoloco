// Composition root (AD-2): one non-blocking Mongoose loop on core 0.

#include <cstdint>
#include <cstdio>
#include <string_view>

#include "adapters/platform/mongoose_clock.hpp"
#include "adapters/platform/sntp_clock.hpp"
#include "adapters/platform/wifi_link.hpp"
#include "adapters/store/compiled_config_store.hpp"
#include "adapters/store/flash_config_store.hpp"
#include "core/boot_status.hpp"
#include "core/status.hpp"
#include "mongoose.h"
#include "pico/stdlib.h"

namespace picoloco::app {
namespace {

constexpr std::uint64_t kStatusReportPeriodMs = 5000;
constexpr std::uint64_t kTimeSyncPollPeriodMs = 1000;
constexpr int kPollTimeoutMs = 10;

const adapters::store::CompiledConfigStore compiled_config;
core::Status status = core::Status::kStarting;
mg_mgr mgr;
const adapters::platform::MongooseClock mongoose_clock;
adapters::platform::WifiLink wifi(mgr, mongoose_clock);
adapters::platform::SntpClock sntp(mgr, mongoose_clock);

// Prints only the status name and the IP, never configuration values.
void report_status(void*) {
  const std::string_view name = core::to_string(status);
  if (wifi.ready()) {
    std::printf("picoloco: status=%.*s ip=%s\n", static_cast<int>(name.size()), name.data(),
                wifi.ip_text().data());
  } else {
    std::printf("picoloco: status=%.*s\n", static_cast<int>(name.size()), name.data());
  }
}

void poll_time_sync(void*) { sntp.poll(wifi.ready()); }

}  // namespace
}  // namespace picoloco::app

int main() {
  using namespace picoloco::app;

  // Before USB stdio starts: a boot-time record write runs with interrupts
  // disabled.
  const picoloco::adapters::store::FlashConfigStore config_store(compiled_config.config());
  stdio_init_all();
  // First Mongoose call: at the default DEBUG level, joining prints the SSID.
  mg_log_set(MG_LL_INFO);
  if (config_store.boot_write_failed()) {
    std::printf("picoloco: config record write failed; using compiled values\n");
  }
  status = picoloco::core::boot_status(config_store.config());

  mg_mgr_init(&mgr);
  if (config_store.config().has_wifi_credentials()) {
    wifi.start(config_store.config());
  }
  mg_timer_add(&mgr, kStatusReportPeriodMs, MG_TIMER_REPEAT, report_status, nullptr);
  mg_timer_add(&mgr, kTimeSyncPollPeriodMs, MG_TIMER_REPEAT, poll_time_sync, nullptr);
  for (;;) {
    mg_mgr_poll(&mgr, kPollTimeoutMs);
  }
}
