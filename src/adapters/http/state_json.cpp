#include "adapters/http/state_json.hpp"

#include <optional>
#include <string_view>

#include "adapters/http/api_error.hpp"
#include "core/fixed_string.hpp"
#include "core/status.hpp"

namespace picoloco::adapters::http {
namespace {

using Command = core::CommandQueue::Command;
using CommandClass = core::CommandClass;
using Device = core::PlaybackModel::Device;
using Track = core::PlaybackModel::Track;

const char* boolean(bool value) { return value ? "true" : "false"; }

// Prints `text` as a JSON string. mg_print_esc() takes a length of 0 to mean
// "up to the NUL", which the NUL-terminated c_str() makes safe for "".
template <std::size_t N>
std::size_t print_text(mg_pfn_t out, void* arg, const core::FixedString<N>& text) {
  return mg_xprintf(out, arg, "%m", mg_print_esc, static_cast<int>(text.size()), text.c_str());
}

std::size_t print_track(mg_pfn_t out, void* arg, const std::optional<Track>& track) {
  if (!track) {
    return mg_xprintf(out, arg, "null");
  }
  std::size_t n = mg_xprintf(out, arg, "{\"title\":");
  n += print_text(out, arg, track->title);
  n += mg_xprintf(out, arg, ",\"artist\":");
  n += print_text(out, arg, track->artist);
  n += mg_xprintf(out, arg, ",\"cover_url\":");
  n += print_text(out, arg, track->cover_url);
  n += mg_xprintf(out, arg, ",\"duration_ms\":%u}", static_cast<unsigned>(track->duration_ms));
  return n;
}

// Prints `text`, a fixed vocabulary word, as a JSON string.
std::size_t print_word(mg_pfn_t out, void* arg, std::string_view text) {
  return mg_xprintf(out, arg, "\"%.*s\"", static_cast<int>(text.size()), text.data());
}

// "code":"<CODE>","message":"<text>", the fields both error shapes share.
std::size_t print_error_fields(mg_pfn_t out, void* arg, core::ApiError error) {
  const std::string_view text = message(error);
  std::size_t n = mg_xprintf(out, arg, "\"code\":");
  n += print_word(out, arg, core::to_string(error));
  n += mg_xprintf(out, arg, ",\"message\":%m", mg_print_esc, static_cast<int>(text.size()),
                  text.data());
  return n;
}

std::size_t print_command(mg_pfn_t out, void* arg, const Command* command) {
  if (command == nullptr) {
    return mg_xprintf(out, arg, "null");
  }
  std::size_t n = mg_xprintf(out, arg, "{\"id\":%lu,\"kind\":",
                             static_cast<unsigned long>(command->id));
  n += print_word(out, arg, core::to_string(command->kind));
  n += mg_xprintf(out, arg, ",\"state\":");
  n += print_word(out, arg, core::to_string(command->state));
  n += mg_xprintf(out, arg, ",\"error\":");
  if (command->error) {
    n += mg_xprintf(out, arg, "{");
    n += print_error_fields(out, arg, *command->error);
    n += mg_xprintf(out, arg, "}");
  } else {
    n += mg_xprintf(out, arg, "null");
  }
  n += mg_xprintf(out, arg, "}");
  return n;
}

std::size_t print_commands(mg_pfn_t out, void* arg, const core::CommandQueue& commands) {
  std::size_t n = mg_xprintf(out, arg, "{\"transport\":");
  n += print_command(out, arg, commands.latest(CommandClass::kTransport));
  n += mg_xprintf(out, arg, ",\"volume\":");
  n += print_command(out, arg, commands.latest(CommandClass::kVolume));
  n += mg_xprintf(out, arg, ",\"device\":");
  n += print_command(out, arg, commands.latest(CommandClass::kDevice));
  n += mg_xprintf(out, arg, "}");
  return n;
}

std::size_t print_device(mg_pfn_t out, void* arg, const Device& device) {
  std::size_t n = mg_xprintf(out, arg, "{\"id\":");
  n += print_text(out, arg, device.id);
  n += mg_xprintf(out, arg, ",\"name\":");
  n += print_text(out, arg, device.name);
  n += mg_xprintf(out, arg, ",\"type\":");
  n += print_text(out, arg, device.type);
  n += mg_xprintf(out, arg, ",\"active\":%s,\"restricted\":%s,\"supports_volume\":%s}",
                  boolean(device.active), boolean(device.restricted),
                  boolean(device.supports_volume));
  return n;
}

}  // namespace

std::size_t print_state_json(mg_pfn_t out, void* arg, va_list* ap) {
  const StateJson& state = *va_arg(*ap, const StateJson*);
  const core::PlaybackModel& model = state.model;
  const std::optional<std::uint64_t> success_ms = model.last_success_ms();
  const std::uint64_t age_ms =
      success_ms && state.now_ms > *success_ms ? state.now_ms - *success_ms : 0;
  const std::string_view status = core::to_string(model.status());
  // Unsigned, so it wraps rather than overflows.
  const std::uint32_t seq = model.seq() + state.commands.revision();

  std::size_t n = mg_xprintf(
      out, arg,
      "{\"v\":1,\"status\":\"%.*s\",\"seq\":%u,\"age_ms\":%llu,\"retry_after_s\":%u,\"track\":",
      static_cast<int>(status.size()), status.data(), static_cast<unsigned>(seq), age_ms,
      static_cast<unsigned>(model.retry_after_s(state.now_ms)));
  n += print_track(out, arg, model.track());
  n += mg_xprintf(out, arg, ",\"progress_ms\":%u,\"active_device_id\":",
                  static_cast<unsigned>(model.progress_ms()));
  n += model.active_device_id().empty() ? mg_xprintf(out, arg, "null")
                                        : print_text(out, arg, model.active_device_id());
  const core::PlaybackModel::Volume& volume = model.volume();
  n += mg_xprintf(out, arg, ",\"volume\":{\"supported\":%s,\"percent\":",
                  boolean(volume.supported));
  n += volume.percent ? mg_xprintf(out, arg, "%u", static_cast<unsigned>(*volume.percent))
                      : mg_xprintf(out, arg, "null");
  n += mg_xprintf(out, arg, "},\"devices\":[");
  const char* separator = "";
  for (const Device& device : model.devices()) {
    n += mg_xprintf(out, arg, "%s", separator);
    n += print_device(out, arg, device);
    separator = ",";
  }
  n += mg_xprintf(out, arg, "],\"commands\":");
  n += print_commands(out, arg, state.commands);
  n += mg_xprintf(out, arg, "}");
  return n;
}

std::size_t print_error_json(mg_pfn_t out, void* arg, va_list* ap) {
  const ErrorJson& reply = *va_arg(*ap, const ErrorJson*);
  std::size_t n = mg_xprintf(out, arg, "{\"v\":1,\"error\":{");
  n += print_error_fields(out, arg, reply.error);
  if (reply.error == core::ApiError::kRateLimited) {
    n += mg_xprintf(out, arg, ",\"retry_after_s\":%lu",
                    static_cast<unsigned long>(reply.retry_after_s));
  }
  n += mg_xprintf(out, arg, "}}");
  return n;
}

}  // namespace picoloco::adapters::http
