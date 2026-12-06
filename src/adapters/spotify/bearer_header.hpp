#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "core/token_manager.hpp"

namespace picoloco::adapters::spotify {

// The header line that authorizes a Web API request (AD-6).
inline constexpr std::string_view kBearerPrefix = "Authorization: Bearer ";

// The header line of a request with a JSON body.
inline constexpr std::string_view kJsonContentType = "Content-Type: application/json\r\n";

// Fits the prefix, the longest access token and the line ending, then
// kJsonContentType.
inline constexpr std::size_t kBearerHeaderCapacity = 1048 + kJsonContentType.size();
using BearerHeader = std::array<char, kBearerHeaderCapacity>;

// Writes "Authorization: Bearer <token>\r\n", then `extra_lines`, each ending
// in "\r\n", into `buffer` and returns a view of it. For an empty token, or
// extra lines that would not fit, it returns an empty view and leaves
// `buffer` zeroed. The header holds the token: zero `buffer` once the request
// has been sent.
std::string_view build_bearer_header(const core::TokenManager::AccessToken& access_token,
                                     BearerHeader& buffer, std::string_view extra_lines = {});

}  // namespace picoloco::adapters::spotify
