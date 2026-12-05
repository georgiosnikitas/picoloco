#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "core/token_manager.hpp"

namespace picoloco::adapters::spotify {

// The header line that authorizes a Web API request (AD-6).
inline constexpr std::string_view kBearerPrefix = "Authorization: Bearer ";

// Fits the prefix, the longest access token and the line ending.
inline constexpr std::size_t kBearerHeaderCapacity = 1048;
using BearerHeader = std::array<char, kBearerHeaderCapacity>;

// Writes "Authorization: Bearer <token>\r\n" into `buffer` and returns a view
// of it, or an empty view, with `buffer` zeroed, for an empty token. The
// header holds the token: zero `buffer` once the request has been sent.
std::string_view build_bearer_header(const core::TokenManager::AccessToken& access_token,
                                     BearerHeader& buffer);

}  // namespace picoloco::adapters::spotify
