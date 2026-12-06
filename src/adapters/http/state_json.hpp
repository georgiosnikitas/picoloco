#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>

#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/playback_model.hpp"
#include "mongoose.h"

namespace picoloco::adapters::http {

// What print_state_json() prints: the cached model and the latest command of
// each class, as they stand at `now_ms`.
struct StateJson {
  const core::PlaybackModel& model;
  const core::CommandQueue& commands;
  std::uint64_t now_ms;
};

// A %M printer for the AD-5 v1 snapshot, so it streams straight into the
// connection with no JSON buffer:
//   mg_http_reply(c, 200, headers, "%M", print_state_json, &state);
// It takes one argument, a `const StateJson*`. seq is the model's seq plus
// the queue's revision, so it goes up whenever anything printed changes.
// age_ms counts from the last successful poll, or is 0 before one.
// retry_after_s is the whole seconds left of the shared rate-limit wait,
// rounded up, while the status is rate_limited, and 0 in every other status.
// Each commands entry is null before the first command of its class, else
// {"id","kind","state","error"}, where error is null unless it failed.
// Strings are escaped with mg_print_esc(); the model holds no NUL or control
// characters for it to pass through.
std::size_t print_state_json(mg_pfn_t out, void* arg, va_list* ap);

// What print_error_json() prints: a refusal and, for RATE_LIMITED only, the
// wait to report.
struct ErrorJson {
  core::ApiError error;
  std::uint32_t retry_after_s;
};

// A %M printer for the AD-5 error envelope,
// {"v":1,"error":{"code":"<CODE>","message":"<text>"}}, with
// "retry_after_s":<n> inside error for RATE_LIMITED. It takes one argument,
// a `const ErrorJson*`.
std::size_t print_error_json(mg_pfn_t out, void* arg, va_list* ap);

}  // namespace picoloco::adapters::http
