#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>

#include "core/playback_model.hpp"
#include "mongoose.h"

namespace picoloco::adapters::http {

// What print_state_json() prints: the cached model as it stands at `now_ms`.
struct StateJson {
  const core::PlaybackModel& model;
  std::uint64_t now_ms;
};

// A %M printer for the AD-5 v1 snapshot, so it streams straight into the
// connection with no JSON buffer:
//   mg_http_reply(c, 200, headers, "%M", print_state_json, &state);
// It takes one argument, a `const StateJson*`. age_ms counts from the last
// successful poll, or is 0 before one. Strings are escaped with
// mg_print_esc(); the model holds no NUL or control characters for it to
// pass through.
std::size_t print_state_json(mg_pfn_t out, void* arg, va_list* ap);

}  // namespace picoloco::adapters::http
