#include "adapters/http/diag_json.hpp"

#include "core/log_level.hpp"

namespace picoloco::adapters::http {
namespace {

// Prints `text` as a JSON string. mg_print_esc() takes a length of 0 to mean
// "up to the NUL", and a log message is not NUL-terminated, so an empty text
// prints "" without it.
std::size_t print_string(mg_pfn_t out, void* arg, std::string_view text) {
  if (text.empty()) {
    return mg_xprintf(out, arg, "\"\"");
  }
  return mg_xprintf(out, arg, "%m", mg_print_esc, static_cast<int>(text.size()), text.data());
}

std::size_t print_memory(mg_pfn_t out, void* arg, const core::MemoryMarks& memory) {
  return mg_xprintf(out, arg,
                    "{\"static_bytes\":%lu,\"stack_high_water_bytes\":%lu,"
                    "\"heap_high_water_bytes\":%lu,\"heap_in_use_bytes\":%lu}",
                    static_cast<unsigned long>(memory.static_bytes),
                    static_cast<unsigned long>(memory.stack_high_water_bytes),
                    static_cast<unsigned long>(memory.heap_high_water_bytes),
                    static_cast<unsigned long>(memory.heap_in_use_bytes));
}

std::size_t print_retry(mg_pfn_t out, void* arg, const core::RetryState& retry,
                        std::uint64_t now_ms) {
  const std::uint64_t retry_in_ms =
      retry.failures > 0 && retry.next_attempt_ms > now_ms ? retry.next_attempt_ms - now_ms : 0;
  return mg_xprintf(out, arg, "{\"failures\":%lu,\"retry_in_ms\":%llu}",
                    static_cast<unsigned long>(retry.failures),
                    static_cast<unsigned long long>(retry_in_ms));
}

std::size_t print_backoff(mg_pfn_t out, void* arg, const DiagBackoff& backoff,
                          std::uint64_t now_ms) {
  std::size_t n = mg_xprintf(out, arg, "{\"rate_limit\":");
  n += print_retry(out, arg, backoff.rate_limit, now_ms);
  n += mg_xprintf(out, arg, ",\"time_sync\":");
  n += print_retry(out, arg, backoff.time_sync, now_ms);
  n += mg_xprintf(out, arg, ",\"token\":");
  n += print_retry(out, arg, backoff.token, now_ms);
  n += mg_xprintf(out, arg, ",\"playback\":");
  n += print_retry(out, arg, backoff.playback, now_ms);
  n += mg_xprintf(out, arg, ",\"devices\":");
  n += print_retry(out, arg, backoff.devices, now_ms);
  n += mg_xprintf(out, arg, "}");
  return n;
}

std::size_t print_outcome(mg_pfn_t out, void* arg, const core::UpstreamOutcome& outcome) {
  std::size_t n = mg_xprintf(out, arg, "{\"at_ms\":%llu,\"method\":",
                             static_cast<unsigned long long>(outcome.at_ms));
  n += print_string(out, arg, outcome.method.view());
  n += mg_xprintf(out, arg, ",\"path\":");
  n += print_string(out, arg, outcome.path.view());
  if (outcome.failure == core::UpstreamFailure::kNone) {
    n += mg_xprintf(out, arg, ",\"status\":%d,\"failure\":null", outcome.status);
  } else {
    n += mg_xprintf(out, arg, ",\"status\":null,\"failure\":");
    n += print_string(out, arg, core::to_string(outcome.failure));
  }
  n += mg_xprintf(out, arg, ",\"duration_ms\":%llu}",
                  static_cast<unsigned long long>(outcome.duration_ms));
  return n;
}

}  // namespace

std::size_t print_diag_json(mg_pfn_t out, void* arg, va_list* ap) {
  const DiagJson& report = *va_arg(*ap, const DiagJson*);
  const PlatformFacts& facts = report.facts;
  std::size_t n = mg_xprintf(out, arg, "{\"v\":1,\"uptime_ms\":%llu,\"reset_reason\":",
                             static_cast<unsigned long long>(report.uptime_ms));
  n += print_string(out, arg, facts.reset_reason);
  n += mg_xprintf(out, arg, ",\"wifi\":");
  n += print_string(out, arg, facts.wifi);
  n += mg_xprintf(out, arg, ",\"sntp\":");
  n += print_string(out, arg, facts.time_synced ? "synced" : "waiting");
  n += mg_xprintf(out, arg, ",\"spotify\":");
  n += print_string(out, arg, core::to_string(report.spotify));
  n += mg_xprintf(out, arg, ",\"backoff\":");
  n += print_backoff(out, arg, report.backoff, report.uptime_ms);
  n += mg_xprintf(out, arg, ",\"memory\":");
  n += print_memory(out, arg, facts.memory);
  n += mg_xprintf(out, arg, ",\"connections\":{\"inbound\":%lu,\"outbound\":%lu},\"upstream\":[",
                  static_cast<unsigned long>(report.inbound_connections),
                  static_cast<unsigned long>(facts.outbound_connections));
  const char* separator = "";
  report.upstream.for_each([&](const core::UpstreamOutcome& outcome) {
    n += mg_xprintf(out, arg, "%s", separator);
    n += print_outcome(out, arg, outcome);
    separator = ",";
  });
  n += mg_xprintf(out, arg, "],\"log\":[");
  separator = "";
  report.log.for_each([&](std::uint64_t at_ms, core::LogLevel level, std::string_view text) {
    n += mg_xprintf(out, arg, "%s{\"at_ms\":%llu,\"level\":", separator,
                    static_cast<unsigned long long>(at_ms));
    n += print_string(out, arg, core::to_string(level));
    n += mg_xprintf(out, arg, ",\"text\":");
    n += print_string(out, arg, text);
    n += mg_xprintf(out, arg, "}");
    separator = ",";
  });
  n += mg_xprintf(out, arg, "]}");
  return n;
}

}  // namespace picoloco::adapters::http
