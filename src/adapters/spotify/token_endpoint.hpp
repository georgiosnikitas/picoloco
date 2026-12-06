#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "core/provisioned_config.hpp"
#include "core/secret.hpp"
#include "core/token_manager.hpp"
#include "mongoose.h"

namespace picoloco::adapters::spotify {

// Spotify's token endpoint for PKCE clients (AD-6): the renewal is
// "POST /api/token" to accounts.spotify.com with a form body that carries the
// refresh token and the client ID, and nothing else.
inline constexpr std::string_view kTokenTarget = "/api/token";
inline constexpr std::string_view kFormHeader = "Content-Type: application/x-www-form-urlencoded\r\n";

// Fits the longest body, 1778 bytes with every byte of both values escaped as
// "%XX", plus the 2 bytes mg_url_encode() needs past its last escape.
inline constexpr std::size_t kRefreshBodyCapacity = 1780;
using RefreshBody = std::array<char, kRefreshBodyCapacity>;

// Writes "grant_type=refresh_token&refresh_token=<token>&client_id=<id>", both
// values URL-encoded, into `buffer` and returns a view of it. On failure,
// such as an empty value, it returns an empty view and leaves `buffer` zeroed.
// The body holds secrets: zero `buffer` once the request has been sent.
std::string_view build_refresh_body(
    const core::Secret<core::ProvisionedConfig::kClientIdCapacity>& client_id,
    const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token,
    RefreshBody& buffer);

// Classifies a token endpoint response. The reply's token views point into
// `response`, so they are valid only as long as it is.
//  - kGranted: a 200 whose JSON has a string access_token, a token_type of
//    "Bearer" in any case, a digits-only expires_in and, optionally, a string
//    refresh_token. Each token is the raw text between its quotes; the
//    TokenManager decides whether it is usable.
//  - kInvalidGrant: a 4xx other than 429 whose JSON error is "invalid_grant".
//  - kRateLimited: any 429, with its Retry-After when that is 1 to 9 digits,
//    else none.
//  - kFailed: anything else.
core::TokenManager::Reply parse_token_reply(const mg_http_message& response);

}  // namespace picoloco::adapters::spotify
