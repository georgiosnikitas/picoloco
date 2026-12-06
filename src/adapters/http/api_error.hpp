#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>

#include "core/command.hpp"

namespace picoloco::adapters::http {

// The header lines of every console API reply, whatever its status.
inline constexpr char kJsonHeaders[] =
    "Content-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n";

// kJsonHeaders, the longest Retry-After line and the NUL.
inline constexpr std::size_t kErrorHeadersCapacity =
    sizeof(kJsonHeaders) - 1 + sizeof("Retry-After: 4294967295\r\n");
using ErrorHeaders = std::array<char, kErrorHeadersCapacity>;

// The header lines of a reply refused with `error`: kJsonHeaders, and for
// RATE_LIMITED also "Retry-After: <retry_after_s>\r\n" (AD-5). The result
// may point into `buffer`.
inline const char* error_headers(core::ApiError error, std::uint32_t retry_after_s,
                                 ErrorHeaders& buffer) {
  if (error != core::ApiError::kRateLimited) {
    return kJsonHeaders;
  }
  std::snprintf(buffer.data(), buffer.size(), "%sRetry-After: %lu\r\n", kJsonHeaders,
                static_cast<unsigned long>(retry_after_s));
  return buffer.data();
}

// The HTTP status that answers a request refused with `error` (AD-5). The two
// upstream codes only ever appear in a command's state, never as a reply.
constexpr int http_status(core::ApiError error) {
  switch (error) {
    case core::ApiError::kBadRequest:
      return 400;
    case core::ApiError::kNoActiveDevice:
      return 404;
    case core::ApiError::kRestrictedDevice:
    case core::ApiError::kVolumeUnsupported:
      return 409;
    case core::ApiError::kRateLimited:
      return 429;
    case core::ApiError::kUnprovisioned:
    case core::ApiError::kOffline:
    case core::ApiError::kAuthExpired:
    case core::ApiError::kStarting:
    case core::ApiError::kUpstreamTimeout:
    case core::ApiError::kUpstreamRejected:
      return 503;
  }
  return 503;
}

// The fixed, plain-ASCII message for `error`: no '"' or '\', and it starts
// with a proper noun, so it reads well after the console's "<Action> didn't
// go through" prefix.
constexpr std::string_view message(core::ApiError error) {
  switch (error) {
    case core::ApiError::kBadRequest:
      return "PicoLoco didn't understand the request.";
    case core::ApiError::kNoActiveDevice:
      return "Spotify has no active device.";
    case core::ApiError::kRestrictedDevice:
      return "Spotify won't let PicoLoco control this device.";
    case core::ApiError::kVolumeUnsupported:
      return "Spotify can't set this device's volume.";
    case core::ApiError::kRateLimited:
      return "Spotify asked PicoLoco to slow down.";
    case core::ApiError::kUnprovisioned:
      return "PicoLoco isn't set up for Spotify yet.";
    case core::ApiError::kOffline:
      return "PicoLoco can't reach the internet.";
    case core::ApiError::kAuthExpired:
      return "Spotify needs re-authorizing.";
    case core::ApiError::kStarting:
      return "PicoLoco is still connecting to Spotify.";
    case core::ApiError::kUpstreamTimeout:
      return "Spotify couldn't be reached in time.";
    case core::ApiError::kUpstreamRejected:
      return "Spotify didn't accept it.";
  }
  return "";
}

}  // namespace picoloco::adapters::http
