#pragma once

#include <string_view>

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

}  // namespace picoloco::adapters::spotify
