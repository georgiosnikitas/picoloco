// Composition root (AD-2): one non-blocking Mongoose loop on core 0.

#include <cstdint>
#include <string_view>

#include "adapters/http/console_server.hpp"
#include "adapters/http/diag_json.hpp"
#include "adapters/http/web_files.hpp"
#include "adapters/platform/chip_diagnostics.hpp"
#include "adapters/platform/mongoose_clock.hpp"
#include "adapters/platform/sntp_clock.hpp"
#include "adapters/platform/usb_log.hpp"
#include "adapters/platform/wifi_link.hpp"
#include "adapters/spotify/recording_sender.hpp"
#include "adapters/spotify/upstream_dispatcher.hpp"
#include "adapters/spotify/upstream_transport.hpp"
#include "adapters/store/compiled_config_store.hpp"
#include "adapters/store/flash_config_store.hpp"
#include "core/boot_status.hpp"
#include "core/command_queue.hpp"
#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "core/playback_model.hpp"
#include "core/poller.hpp"
#include "core/status.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_outcomes.hpp"
#include "core/upstream_scheduler.hpp"
#include "hardware/watchdog.h"
#include "mongoose.h"
#include "pico/stdlib.h"

namespace picoloco::app {
namespace {

// Mongoose's log sink prints only when MG_ENABLE_POSIX_FS is set. Keeping it 0
// keeps Mongoose's messages and hex dumps, and any upstream bytes in them, off
// USB serial; and nothing hands them to the PicoLoco log, so they never reach
// its RAM log either.
static_assert(MG_ENABLE_POSIX_FS == 0, "Mongoose must not print to USB serial");
// AD-10's buffer limits. Host builds of Mongoose ignore mongoose_config.h, so
// only the firmware can show that it sees them.
static_assert(MG_IO_SIZE == 2048, "Mongoose must grow its buffers 2048 bytes at a time");
static_assert(MG_MAX_RECV_SIZE == 20480, "Mongoose must receive at most 20480 bytes at once");

// Only a Debug build prints the log on USB serial; every build keeps it in RAM
// for GET /api/diag (AD-12).
#ifdef PICOLOCO_DEBUG_BUILD
constexpr bool kLogEcho = true;
#else
constexpr bool kLogEcho = false;
#endif

constexpr std::uint64_t kStatusReportPeriodMs = 5000;
constexpr std::uint64_t kTimeSyncPollPeriodMs = 1000;
constexpr int kPollTimeoutMs = 10;
// A main-loop pass that takes this long has hung (AD-11).
constexpr std::uint32_t kWatchdogTimeoutMs = 8000;
constexpr const char* kConsoleUrl = "http://0.0.0.0:80";

const adapters::store::CompiledConfigStore compiled_config;
// The single cached snapshot (AD-3); only the poller writes it.
core::PlaybackModel model;
mg_mgr mgr;
const adapters::platform::MongooseClock mongoose_clock;
// The one log: kept in RAM in every build, printed in a Debug build.
core::LogRing log_ring;
adapters::platform::UsbLog usb_log(log_ring, mongoose_clock, kLogEcho);
adapters::platform::WifiLink wifi(mgr, mongoose_clock, usb_log);
adapters::platform::SntpClock sntp(mgr, mongoose_clock, usb_log);
adapters::spotify::UpstreamTransport transport(mgr, mongoose_clock, sntp.time_sync());
// Every upstream request goes through the recorder, which keeps the newest
// outcomes for GET /api/diag.
core::UpstreamOutcomes upstream_outcomes;
adapters::spotify::RecordingSender recorder(transport, upstream_outcomes, mongoose_clock);
// Read once at boot.
std::string_view reset_reason = "unknown";

// The platform facts of each GET /api/diag report.
class ChipDiagSource final : public adapters::http::DiagSource {
 public:
  adapters::http::PlatformFacts facts() const override {
    return {reset_reason,
            wifi.status(),
            sntp.time_sync().trusted(),
            transport.open_connections(),
            adapters::platform::memory_marks(),
            sntp.time_sync().retry_state()};
  }
};
const ChipDiagSource diag_source;

// Logs only the status name and the IP, never configuration values. It is a
// debug line, so only a Debug build prints it and the RAM log never keeps it.
void report_status(void*) {
  const std::string_view name = core::to_string(model.status());
  if (wifi.ready()) {
    usb_log.writef(core::LogLevel::kDebug, "status=%.*s ip=%s", static_cast<int>(name.size()),
                   name.data(), wifi.ip_text().data());
  } else {
    usb_log.writef(core::LogLevel::kDebug, "status=%.*s", static_cast<int>(name.size()),
                   name.data());
  }
}

void poll_time_sync(void*) { sntp.poll(wifi.ready()); }

#ifdef PICOLOCO_DEBUG_BUILD
// The Debug hang (AD-11): nothing feeds the watchdog any more, so it resets
// the Pico about 8 s later. The empty asm is a side effect, which keeps the
// compiler from dropping the loop.
[[noreturn]] void hang_until_watchdog_reset() {
  for (;;) {
    __asm volatile("");
  }
}
#endif

}  // namespace
}  // namespace picoloco::app

int main() {
  using namespace picoloco::app;
  using picoloco::core::LogLevel;

  // First of all: nothing has used the stack deeper, taken heap or armed the
  // watchdog yet.
  picoloco::adapters::platform::start_memory_marks();
  reset_reason = picoloco::adapters::platform::read_reset_reason();
  // Before USB stdio starts: a boot-time record write runs with interrupts
  // disabled. Static storage keeps the configuration off the main stack.
  static picoloco::adapters::store::FlashConfigStore config_store(compiled_config.config());
  stdio_init_all();
  // First Mongoose call. Its log sink is silent in this build (see the
  // MG_ENABLE_POSIX_FS check), and INFO level keeps debug output and the SSID
  // out anyway.
  mg_log_set(MG_LL_INFO);
  if (config_store.boot_write_failed()) {
    usb_log.write(LogLevel::kError, "config record write failed; using compiled values");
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
      recorder, scheduler, tokens, poller, commands, config_store, config_store, mongoose_clock,
      usb_log);
  static picoloco::adapters::http::ConsoleServer console(mgr, model, poller, tokens, commands,
                                                         mongoose_clock, log_ring,
                                                         upstream_outcomes, diag_source);

  mg_mgr_init(&mgr);
  // Wi-Fi first: its mg_tcpip_init() sets the per-connection state size of
  // Mongoose's built-in TCP/IP stack, so a connection created before it, such
  // as the console's listener, would lack that state, and mg_mgr_poll() would
  // read the next heap block (the Wi-Fi transmit buffer) as it and crash.
  if (config_store.config().has_wifi_credentials()) {
    wifi.start(config_store.config());
  }
  if (!console.start(picoloco_web_files, kConsoleUrl)) {
    usb_log.write(LogLevel::kError, "console listen failed");
  }
  mg_timer_add(&mgr, kStatusReportPeriodMs, MG_TIMER_REPEAT, report_status, nullptr);
  mg_timer_add(&mgr, kTimeSyncPollPeriodMs, MG_TIMER_REPEAT, poll_time_sync, nullptr);
  // Armed last (AD-11): everything that blocks, the config write, USB stdio
  // and the Wi-Fi chip's start, is done, and the loop only polls. It pauses
  // while a debugger halts the core.
  watchdog_enable(kWatchdogTimeoutMs, true);
  for (;;) {
    // The only place that feeds it.
    watchdog_update();
    mg_mgr_poll(&mgr, kPollTimeoutMs);
    // Saves and sends from the loop, never from a Mongoose callback.
    dispatcher.poll(wifi.ready() && sntp.time_sync().trusted());
#ifdef PICOLOCO_DEBUG_BUILD
    if (console.hang_requested()) {
      hang_until_watchdog_reset();
    }
#endif
  }
}
