#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/log_ring.hpp"
#include "core/memory_marks.hpp"
#include "core/status.hpp"
#include "core/upstream_outcomes.hpp"
#include "mongoose.h"

namespace picoloco::adapters::http {

// What only the platform knows, gathered for each report.
struct PlatformFacts {
  std::string_view reset_reason;  // e.g. "power_on", read once at boot
  std::string_view wifi;          // "off", "joining" or "online"
  bool time_synced = false;
  std::size_t outbound_connections = 0;  // Upstream connections open now
  core::MemoryMarks memory;
};

// Supplies the platform facts of GET /api/diag; the firmware gathers them
// from the chip and its adapters, and tests substitute a fake.
class DiagSource {
 public:
  virtual PlatformFacts facts() const = 0;

 protected:
  DiagSource() = default;
  DiagSource(const DiagSource&) = default;
  DiagSource& operator=(const DiagSource&) = default;
  ~DiagSource() = default;
};

// What print_diag_json() prints, as it stands at `uptime_ms`.
struct DiagJson {
  std::uint64_t uptime_ms;
  const PlatformFacts& facts;
  core::Status spotify;
  std::size_t inbound_connections;
  const core::UpstreamOutcomes& upstream;
  const core::LogRing& log;
};

// A %M printer for the v1 diagnostics report, so it streams straight into
// the connection with no JSON buffer:
//   mg_http_reply(c, 200, headers, "%M", print_diag_json, &report);
// It takes one argument, a `const DiagJson*`, and prints, without white
// space and in this order: v, uptime_ms, reset_reason, wifi, sntp ("synced"
// or "waiting"), spotify (the status), memory {static_bytes,
// stack_high_water_bytes, heap_high_water_bytes, heap_in_use_bytes},
// connections {inbound, outbound}, upstream [{at_ms, method, path, status,
// failure, duration_ms}] and log [{at_ms, level, text}], both oldest first.
// An outcome's status is null with a failure, and its failure null without
// one. Every string is escaped with mg_print_esc(), and an empty one is "".
std::size_t print_diag_json(mg_pfn_t out, void* arg, va_list* ap);

}  // namespace picoloco::adapters::http
