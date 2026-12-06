#pragma once

#include <optional>
#include <string_view>

#include "core/command.hpp"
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
//  - kRateLimited: a 429 with a Retry-After of 1 to 9 digits.
//  - kFailed: anything else.
void parse_player_reply(const mg_http_message& response, core::PlayerReply& reply);

// One of Spotify's player commands (AD-4), sent to api.spotify.com with the
// bearer header and an empty body. There is no query, so no device_id: the
// command acts on whichever device is active when it reaches Spotify.
struct TransportRequest {
  std::string_view method;
  std::string_view target;
};

// The request for a transport kind: play and pause are PUTs, next and prev
// POSTs. Volume and device have none yet.
std::optional<TransportRequest> transport_request(core::CommandKind kind);

// What a command's reply means: none for a 2xx, which Spotify uses to accept
// it; a 404 is NO_ACTIVE_DEVICE, a 429 RATE_LIMITED, and anything else
// UPSTREAM_REJECTED. The body is never read.
std::optional<core::ApiError> command_reply_error(int http_status);

}  // namespace picoloco::adapters::spotify
