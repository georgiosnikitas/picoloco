#include "adapters/spotify/player_endpoint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#include "adapters/spotify/json_text.hpp"
#include "core/playback_model.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Device = core::PlaybackModel::Device;
using DevicesKind = core::DevicesReply::Kind;
using Kind = core::PlayerReply::Kind;
using Track = core::PlaybackModel::Track;

constexpr int kOk = 200;
constexpr int kNoContent = 204;
constexpr int kMultipleChoices = 300;
constexpr int kNotFound = 404;
constexpr int kTooManyRequests = 429;
constexpr std::size_t kAnyDigits = std::numeric_limits<std::size_t>::max();
constexpr std::size_t kMaxPercentDigits = 3;
constexpr std::uint32_t kMaxPercent = 100;
constexpr std::uint32_t kMinCoverWidth = 300;
constexpr unsigned char kFirstPrintable = 0x20;
constexpr std::string_view kHttps = "https://";
constexpr std::string_view kArtistSeparator = ", ";
constexpr std::string_view kVolumePath = "/v1/me/player/volume?volume_percent=";

// The longest transfer body: the ID's every byte escaped as two.
static_assert(kTransferBodyCapacity > std::string_view("{\"device_ids\":[\"\"],\"play\":true}").size() +
                                          2 * core::PlaybackModel::kDeviceIdCapacity,
              "the transfer body must fit the longest ID, escaped, and the NUL");

// The longest volume target: the path, a three-digit level and the NUL.
static_assert(kVolumeTargetCapacity > kVolumePath.size() + kMaxPercentDigits,
              "the volume target must fit the highest level and the NUL");

bool starts_with(std::string_view token, char c) { return !token.empty() && token.front() == c; }

std::optional<bool> boolean(std::string_view token) {
  if (token == "true") {
    return true;
  }
  if (token == "false") {
    return false;
  }
  return std::nullopt;
}

// Calls `visit` with each element of a JSON array token until it returns
// false.
template <typename Visit>
void for_each_element(std::string_view array, Visit visit) {
  if (!starts_with(array, '[')) {
    return;
  }
  const struct mg_str json = mg_str_n(array.data(), array.size());
  struct mg_str value{};
  std::size_t offset = 0;
  while ((offset = mg_json_next(json, offset, nullptr, &value)) > 0) {
    if (!visit(view_of(value))) {
      return;
    }
  }
}

// Spotify lists album images widest first; prefer the smallest one at least
// 300 px wide, else the first.
std::string_view choose_image(std::string_view images) {
  std::string_view first;
  std::string_view chosen;
  std::uint32_t chosen_width = 0;
  for_each_element(images, [&](std::string_view image) {
    if (first.empty()) {
      first = image;
    }
    const std::optional<std::uint32_t> width =
        parse_digits(json_token(image, "$.width"), kAnyDigits);
    if (width && *width >= kMinCoverWidth && (chosen.empty() || *width < chosen_width)) {
      chosen = image;
      chosen_width = *width;
    }
    return true;
  });
  return chosen.empty() ? first : chosen;
}

void parse_artists(std::string_view artists, Track& track) {
  for_each_element(artists, [&track](std::string_view artist) {
    const std::string_view name = json_token(artist, "$.name");
    const std::optional<std::size_t> size = json_text_size(name);
    if (!size || *size == 0) {
      return true;  // Nothing to show for this one.
    }
    if (!track.artist.empty() && !track.artist.append(kArtistSeparator)) {
      return false;
    }
    const std::size_t before = track.artist.size();
    static_cast<void>(append_json_text(name, track.artist));
    return track.artist.size() == before + *size;  // Stop once a name was cut.
  });
}

void parse_cover(std::string_view images, Track& track) {
  const std::string_view url = json_token(choose_image(images), "$.url");
  const std::optional<std::size_t> size = json_text_size(url);
  // A cut URL would point somewhere else, so one that does not fit is dropped.
  if (!size || *size > core::PlaybackModel::kCoverUrlCapacity ||
      !decode_json_text(url, track.cover_url) || !track.cover_url.view().starts_with(kHttps)) {
    track.cover_url.clear();
  }
}

void parse_track(std::string_view item, Track& track) {
  static_cast<void>(decode_json_text(json_token(item, "$.name"), track.title));
  parse_artists(json_token(item, "$.artists"), track);
  parse_cover(json_token(item, "$.album.images"), track);
  track.duration_ms = parse_digits(json_token(item, "$.duration_ms"), kAnyDigits).value_or(0);
}

// The fields both polls read from a device object. A cut ID would name
// another device, so one that does not fit is dropped.
void parse_device_fields(std::string_view json, Device& device) {
  const std::string_view id = json_token(json, "$.id");
  const std::optional<std::size_t> id_size = json_text_size(id);
  if (id_size && *id_size <= core::PlaybackModel::kDeviceIdCapacity) {
    static_cast<void>(decode_json_text(id, device.id));
  }
  static_cast<void>(decode_json_text(json_token(json, "$.name"), device.name));
  static_cast<void>(decode_json_text(json_token(json, "$.type"), device.type));
  device.restricted = boolean(json_token(json, "$.is_restricted")).value_or(false);
  device.supports_volume = boolean(json_token(json, "$.supports_volume")).value_or(false);
}

void parse_device(std::string_view json, Device& device) {
  parse_device_fields(json, device);
  device.active = boolean(json_token(json, "$.is_active")).value_or(false);
}

// A device the device poll keeps: an object whose ID is a string of 1 to 64
// decoded bytes, since a transfer needs one.
bool listable(std::string_view element) {
  if (!starts_with(element, '{')) {
    return false;
  }
  const std::optional<std::size_t> id_size = json_text_size(json_token(element, "$.id"));
  return id_size && *id_size > 0 && *id_size <= core::PlaybackModel::kDeviceIdCapacity;
}

std::optional<std::uint8_t> percent(std::string_view token) {
  const std::optional<std::uint32_t> value = parse_digits(token, kMaxPercentDigits);
  if (!value || *value > kMaxPercent) {
    return std::nullopt;
  }
  return static_cast<std::uint8_t>(*value);
}

}  // namespace

void parse_player_reply(const mg_http_message& response, core::PlayerReply& reply) {
  reply.clear();
  const int status = mg_http_status(&response);
  if (status == kNoContent || (status == kOk && response.body.len == 0)) {
    reply.kind = Kind::kNoPlayback;
    return;
  }
  if (status == kTooManyRequests) {
    const std::optional<std::uint32_t> wait = retry_after_s(response);
    if (wait) {
      reply.kind = Kind::kRateLimited;
      reply.retry_after_s = *wait;
    }
    return;
  }
  const std::string_view body = view_of(response.body);
  if (status != kOk || !starts_with(json_token(body, "$"), '{')) {
    return;
  }
  const std::optional<bool> is_playing = boolean(json_token(body, "$.is_playing"));
  if (!is_playing) {
    return;
  }
  reply.kind = Kind::kPlayback;
  reply.is_playing = *is_playing;
  reply.progress_ms = parse_digits(json_token(body, "$.progress_ms"), kAnyDigits).value_or(0);
  const std::string_view item = json_token(body, "$.item");
  if (starts_with(item, '{') && string_text(json_token(item, "$.type")) == "track") {
    parse_track(item, reply.track.emplace());
  }
  const std::string_view device = json_token(body, "$.device");
  if (starts_with(device, '{')) {
    parse_device(device, reply.device.emplace());
    reply.volume_percent = percent(json_token(device, "$.volume_percent"));
  }
}

void parse_devices_reply(const mg_http_message& response, core::DevicesReply& reply) {
  reply.clear();
  const int status = mg_http_status(&response);
  if (status == kTooManyRequests) {
    const std::optional<std::uint32_t> wait = retry_after_s(response);
    if (wait) {
      reply.kind = DevicesKind::kRateLimited;
      reply.retry_after_s = *wait;
    }
    return;
  }
  const std::string_view body = view_of(response.body);
  if (status != kOk || !starts_with(json_token(body, "$"), '{')) {
    return;
  }
  const std::string_view devices = json_token(body, "$.devices");
  if (!starts_with(devices, '[')) {
    return;
  }
  reply.kind = DevicesKind::kDevices;
  for_each_element(devices, [&reply](std::string_view element) {
    if (listable(element)) {
      // Parsed in place: a Device is too big to build on the stack.
      parse_device_fields(element, reply.devices[reply.count++]);
    }
    return reply.count < reply.devices.size();
  });
}

std::optional<TransportRequest> transport_request(core::CommandKind kind) {
  switch (kind) {
    case core::CommandKind::kPlay:
      return TransportRequest{"PUT", "/v1/me/player/play"};
    case core::CommandKind::kPause:
      return TransportRequest{"PUT", "/v1/me/player/pause"};
    case core::CommandKind::kNext:
      return TransportRequest{"POST", "/v1/me/player/next"};
    case core::CommandKind::kPrev:
      return TransportRequest{"POST", "/v1/me/player/previous"};
    case core::CommandKind::kVolume:
    case core::CommandKind::kDevice:
      break;
  }
  return std::nullopt;
}

std::string_view build_transfer_body(std::string_view device_id, TransferBody& buffer) {
  buffer.fill('\0');
  // mg_print_esc() stops at a NUL and leaves other control characters raw.
  const bool plain = std::none_of(device_id.begin(), device_id.end(), [](char c) {
    return static_cast<unsigned char>(c) < kFirstPrintable;
  });
  if (device_id.empty() || !plain) {
    return {};
  }
  const std::size_t size =
      mg_snprintf(buffer.data(), buffer.size(), "{\"device_ids\":[%m],\"play\":true}",
                  mg_print_esc, static_cast<int>(device_id.size()), device_id.data());
  if (size >= buffer.size()) {
    buffer.fill('\0');
    return {};
  }
  return std::string_view(buffer.data(), size);
}

std::string_view build_volume_target(std::uint8_t percent, VolumeTarget& buffer) {
  buffer.fill('\0');
  if (percent > kMaxPercent) {
    return {};
  }
  const std::size_t size =
      mg_snprintf(buffer.data(), buffer.size(), "%.*s%u", static_cast<int>(kVolumePath.size()),
                  kVolumePath.data(), static_cast<unsigned>(percent));
  return std::string_view(buffer.data(), size);
}

std::optional<core::ApiError> command_reply_error(int http_status) {
  if (http_status >= kOk && http_status < kMultipleChoices) {
    return std::nullopt;
  }
  if (http_status == kNotFound) {
    return core::ApiError::kNoActiveDevice;
  }
  if (http_status == kTooManyRequests) {
    return core::ApiError::kRateLimited;
  }
  return core::ApiError::kUpstreamRejected;
}

}  // namespace picoloco::adapters::spotify
