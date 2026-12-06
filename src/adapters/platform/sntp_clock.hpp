#pragma once

#include <cstdint>

#include "core/time_sync.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/log.hpp"

namespace picoloco::adapters::platform {

// Syncs wall time over Mongoose SNTP on the core::TimeSync schedule (AD-7),
// and logs each attempt's outcome. Mongoose keeps the synced time for TLS
// certificate checks; time_sync() tells upstream adapters whether it can be
// trusted yet. Mongoose holds `this` for each attempt, so it must outlive the
// manager's connections (until mg_mgr_free()).
class SntpClock {
 public:
  // A public pool, never a DHCP-provided server.
  static constexpr char kPoolUrl[] = "udp://pool.ntp.org:123";

  // Replies dated before 2026-11-30T00:00:00Z come from a broken or forged
  // server: they fail the attempt and Mongoose's clock is put back.
  static constexpr std::uint64_t kEarliestPlausibleMs = 1795996800000ULL;

  // `server_url` is for tests; the firmware always uses kPoolUrl.
  SntpClock(mg_mgr& mgr, const ports::Clock& clock, ports::Log& log,
            const char* server_url = kPoolUrl);
  SntpClock(const SntpClock&) = delete;
  SntpClock& operator=(const SntpClock&) = delete;

  // Starts a due attempt while the network is ready; call about once a second.
  void poll(bool network_ready);

  const core::TimeSync& time_sync() const { return time_sync_; }

 private:
  static void on_event(mg_connection* c, int ev, void* ev_data);
  void fail();

  mg_mgr& mgr_;
  const ports::Clock& clock_;
  ports::Log& log_;
  const char* server_url_;
  core::TimeSync time_sync_;
  // Mongoose's wall-clock offset before the attempt in flight.
  std::uint64_t previous_boot_timestamp_ms_ = 0;
};

}  // namespace picoloco::adapters::platform
