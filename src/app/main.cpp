// Composition root (AD-2): one non-blocking Mongoose loop on core 0.

#include <cstdint>
#include <cstdio>
#include <string_view>

#include "adapters/http/console_server.hpp"
#include "adapters/http/web_files.hpp"
#include "adapters/platform/mongoose_clock.hpp"
#include "adapters/platform/sntp_clock.hpp"
#include "adapters/platform/wifi_link.hpp"
#include "adapters/spotify/upstream_dispatcher.hpp"
#include "adapters/spotify/upstream_transport.hpp"
#include "adapters/store/compiled_config_store.hpp"
#include "adapters/store/flash_config_store.hpp"
#include "core/boot_status.hpp"
#include "core/command_queue.hpp"
#include "core/playback_model.hpp"
#include "core/poller.hpp"
#include "core/status.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_scheduler.hpp"
#include "mongoose.h"
#include "pico/stdlib.h"

namespace picoloco::app {
namespace {

// Mongoose's log sink prints only when MG_ENABLE_POSIX_FS is set. Keeping it 0
// keeps Mongoose's messages and hex dumps, and any upstream bytes in them, off
// USB serial.
static_assert(MG_ENABLE_POSIX_FS == 0, "Mongoose must not print to USB serial");

constexpr std::uint64_t kStatusReportPeriodMs = 5000;
constexpr std::uint64_t kTimeSyncPollPeriodMs = 1000;
constexpr int kPollTimeoutMs = 10;
constexpr const char* kConsoleUrl = "http://0.0.0.0:80";

const adapters::store::CompiledConfigStore compiled_config;
// The single cached snapshot (AD-3); only the poller writes it.
core::PlaybackModel model;
mg_mgr mgr;
const adapters::platform::MongooseClock mongoose_clock;
adapters::platform::WifiLink wifi(mgr, mongoose_clock);
adapters::platform::SntpClock sntp(mgr, mongoose_clock);
adapters::spotify::UpstreamTransport transport(mgr, mongoose_clock, sntp.time_sync());

// Prints only the status name and the IP, never configuration values.
void report_status(void*) {
  const std::string_view name = core::to_string(model.status());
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
  // disabled. Static storage keeps the configuration off the main stack.
  static picoloco::adapters::store::FlashConfigStore config_store(compiled_config.config());
  stdio_init_all();
  // First Mongoose call. Its log sink is silent in this build (see the
  // MG_ENABLE_POSIX_FS check), and INFO level keeps debug output and the SSID
  // out anyway.
  mg_log_set(MG_LL_INFO);
  if (config_store.boot_write_failed()) {
    std::printf("picoloco: config record write failed; using compiled values\n");
  }

  // Static storage keeps the tokens, the request secrets, the parsed replies,
  // the device lists, the transfer body, the volume target and the command
  // queue off the main stack.
  static picoloco::core::Poller poller(model, picoloco::core::boot_status(config_store.config()));
  static picoloco::core::TokenManager tokens(config_store.config());
  static picoloco::core::UpstreamScheduler scheduler(tokens);
  // The console queues commands (AD-4); only the dispatcher sends them.
  static picoloco::core::CommandQueue commands;
  static picoloco::adapters::spotify::UpstreamDispatcher dispatcher(
      transport, scheduler, tokens, poller, commands, config_store, config_store, mongoose_clock);
  static picoloco::adapters::http::ConsoleServer console(mgr, model, poller, commands,
                                                         mongoose_clock);

  mg_mgr_init(&mgr);
  if (!console.start(picoloco_web_files, kConsoleUrl)) {
    std::printf("picoloco: console listen failed\n");
  }
  if (config_store.config().has_wifi_credentials()) {
    wifi.start(config_store.config());
  }
  mg_timer_add(&mgr, kStatusReportPeriodMs, MG_TIMER_REPEAT, report_status, nullptr);
  mg_timer_add(&mgr, kTimeSyncPollPeriodMs, MG_TIMER_REPEAT, poll_time_sync, nullptr);
  for (;;) {
    mg_mgr_poll(&mgr, kPollTimeoutMs);
    // Saves and sends from the loop, never from a Mongoose callback.
    dispatcher.poll(wifi.ready() && sntp.time_sync().trusted());
  }
}
