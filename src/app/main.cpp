// Composition root (AD-2): one non-blocking Mongoose loop on core 0.

#include <cstdint>
#include <cstdio>
#include <string_view>

#include "adapters/store/compiled_config_store.hpp"
#include "core/boot_status.hpp"
#include "core/status.hpp"
#include "mongoose.h"
#include "pico/stdlib.h"

namespace picoloco::app {
namespace {

constexpr std::uint64_t kStatusReportPeriodMs = 5000;
constexpr int kPollTimeoutMs = 10;

// Prints only the status name, never configuration values.
void report_status(void* arg) {
  const std::string_view name = core::to_string(*static_cast<const core::Status*>(arg));
  std::printf("picoloco: status=%.*s\n", static_cast<int>(name.size()), name.data());
}

const adapters::store::CompiledConfigStore config_store;
core::Status status = core::Status::kStarting;
mg_mgr mgr;

}  // namespace
}  // namespace picoloco::app

int main() {
  using namespace picoloco::app;

  stdio_init_all();
  status = picoloco::core::boot_status(config_store.config());

  mg_mgr_init(&mgr);
  mg_timer_add(&mgr, kStatusReportPeriodMs, MG_TIMER_REPEAT, report_status, &status);
  for (;;) {
    mg_mgr_poll(&mgr, kPollTimeoutMs);
  }
}
