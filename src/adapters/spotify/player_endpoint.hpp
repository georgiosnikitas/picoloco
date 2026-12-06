#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/command.hpp"
#include "core/devices_reply.hpp"
#include "core/player_reply.hpp"
#include "mongoose.h"

namespace picoloco::adapters::spotify {

// Spotify's Get Playback State (AD-3): "GET <kPlayerTarget>" to
// api.spotify.com, authorized with the bearer header. market=from_token keeps
// the reply small, and additional_types=track leaves out episodes.
inline constexpr std::string_view kPlayerTarget =
    "/v1/me/player?market=from_token&additional_types=track";

// Fills `reply` in place from a /v1/me/player response:
//  - kNoPlayback: a 204, or a 200 with an empty body.
//  - kPlayback: a 200 whose body is a JSON object with a boolean is_playing.
//    progress_ms is 0 unless it is a non-negative integer. A track item gives
//    the track: its name, its artists' names joined with ", ", its duration
//    and the URL of the smallest album image at least 300 px wide (else the
//    first image), kept only when it is https:// and fits. Any other item
//    gives none. A device object gives the device, with an ID kept only when
//    it fits, and its volume_percent when that is an integer from 0 to 100.
//    Strings are decoded and cut to their capacity.
//  - kRateLimited: any 429, with its Retry-After when that is 1 to 9 digits,
//    else none.
//  - kFailed: anything else.
void parse_player_reply(const mg_http_message& response, core::PlayerReply& reply);

// Spotify's Get Available Devices (AD-3): "GET <kDevicesTarget>" to
// api.spotify.com, authorized with the bearer header, with no body.
inline constexpr std::string_view kDevicesTarget = "/v1/me/player/devices";

// Fills `reply` in place from a /v1/me/player/devices response:
//  - kDevices: a 200 whose body is a JSON object with a devices array. Each
//    element that is an object whose id is a JSON string of 1 to 64 decoded
//    bytes becomes a device, in Spotify's order, until 16 are kept; any other
//    element is skipped. name and type are decoded and cut to their
//    capacity, is_restricted and supports_volume count only as booleans, and
//    is_active is never read: none of the devices is active.
//  - kRateLimited: any 429, with its Retry-After when that is 1 to 9 digits,
//    else none.
//  - kFailed: anything else.
void parse_devices_reply(const mg_http_message& response, core::DevicesReply& reply);

// One of Spotify's player commands (AD-4), sent to api.spotify.com with the
// bearer header and an empty body. There is no query, so no device_id: the
// command acts on whichever device is active when it reaches Spotify.
struct TransportRequest {
  std::string_view method;
  std::string_view target;
};

// The request for a transport kind: play and pause are PUTs, next and prev
// POSTs. Volume and device commands have none here: they use their own
// builders, build_volume_target() and build_transfer_body() below.
std::optional<TransportRequest> transport_request(core::CommandKind kind);

// Spotify's Set Playback Volume (AD-4): "PUT <target>" to api.spotify.com,
// with only the bearer header and no body, where the target is
// /v1/me/player/volume?volume_percent=<n>. There is no device_id, so it sets
// the volume of whichever device is active when it reaches Spotify.
inline constexpr std::size_t kVolumeTargetCapacity = 48;
using VolumeTarget = std::array<char, kVolumeTargetCapacity>;

// Writes the target for `percent` into `buffer` and returns a view of it; an
// empty view, with `buffer` zeroed, for a level above 100.
std::string_view build_volume_target(std::uint8_t percent, VolumeTarget& buffer);

// Spotify's Transfer Playback (AD-4): "PUT <kTransferTarget>" to
// api.spotify.com, with the bearer header and kJsonContentType, and a body
// that names exactly one device and starts playback there.
inline constexpr std::string_view kTransferTarget = "/v1/me/player";

// Fits the body for a 64-byte ID whose every byte is escaped.
inline constexpr std::size_t kTransferBodyCapacity = 192;
using TransferBody = std::array<char, kTransferBodyCapacity>;

// Writes {"device_ids":["<device_id>"],"play":true}, the ID escaped as a JSON
// string, into `buffer` and returns a view of it; an empty view for an empty
// ID, one that would not fit, or one holding a control character, which no
// decoded ID does.
std::string_view build_transfer_body(std::string_view device_id, TransferBody& buffer);

// What a command's reply means: none for a 2xx, which Spotify uses to accept
// it; a 404 is NO_ACTIVE_DEVICE, a 429 RATE_LIMITED, and anything else
// UPSTREAM_REJECTED. The body is never read.
std::optional<core::ApiError> command_reply_error(int http_status);

}  // namespace picoloco::adapters::spotify
