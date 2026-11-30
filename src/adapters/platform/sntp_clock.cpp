#include "adapters/platform/sntp_clock.hpp"

#include <cstdint>
#include <cstdio>

namespace picoloco::adapters::platform {
namespace {

std::uint32_t random_u32() {
  std::uint32_t value = 0;
  mg_random(&value, sizeof(value));
  return value;
}

}  // namespace

SntpClock::SntpClock(mg_mgr& mgr, const ports::Clock& clock, const char* server_url)
    : mgr_(mgr), clock_(clock), server_url_(server_url) {}

void SntpClock::poll(bool network_ready) {
  if (!network_ready || !time_sync_.attempt_due(clock_.now_ms())) {
    return;
  }
  previous_boot_timestamp_ms_ = mg_boot_timestamp_ms;
  if (mg_sntp_connect(&mgr_, server_url_, on_event, this) == nullptr) {
    fail();
  }
}

// Mongoose closes the connection after each reply and expires an attempt
// after 3 s, so a close without an accepted MG_EV_SNTP_TIME is a failed
// attempt. Mongoose applies a reply's time before reporting it.
void SntpClock::on_event(mg_connection* c, int ev, void* ev_data) {
  SntpClock& self = *static_cast<SntpClock*>(c->fn_data);
  if (ev == MG_EV_SNTP_TIME && self.time_sync_.in_flight()) {
    if (*static_cast<const std::uint64_t*>(ev_data) < kEarliestPlausibleMs) {
      mg_boot_timestamp_ms = self.previous_boot_timestamp_ms_;
      return;
    }
    self.time_sync_.succeeded(self.clock_.now_ms());
    std::printf("picoloco: time synced\n");
  } else if (ev == MG_EV_CLOSE && self.time_sync_.in_flight()) {
    self.fail();
  }
}

void SntpClock::fail() {
  time_sync_.failed(clock_.now_ms(), random_u32());
  std::printf("picoloco: time sync failed\n");
}

}  // namespace picoloco::adapters::platform
