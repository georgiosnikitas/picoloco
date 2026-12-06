#include "adapters/spotify/bearer_header.hpp"

#include <algorithm>

namespace picoloco::adapters::spotify {
namespace {

constexpr std::string_view kLineEnd = "\r\n";

static_assert(kBearerHeaderCapacity >= kBearerPrefix.size() +
                                           core::TokenManager::kAccessTokenCapacity +
                                           kLineEnd.size() + kJsonContentType.size(),
              "the header buffer must fit the longest access token and the JSON line");

}  // namespace

std::string_view build_bearer_header(const core::TokenManager::AccessToken& access_token,
                                     BearerHeader& buffer, std::string_view extra_lines) {
  buffer.fill('\0');
  // The only read of the access token: TokenManager accepts only visible
  // ASCII without '"' or '\', so the token cannot end the header line.
  const std::string_view token = access_token.expose();
  if (token.empty() ||
      kBearerPrefix.size() + token.size() + kLineEnd.size() + extra_lines.size() > buffer.size()) {
    return {};
  }
  auto end = std::copy(kBearerPrefix.begin(), kBearerPrefix.end(), buffer.begin());
  end = std::copy(token.begin(), token.end(), end);
  end = std::copy(kLineEnd.begin(), kLineEnd.end(), end);
  end = std::copy(extra_lines.begin(), extra_lines.end(), end);
  return std::string_view(buffer.data(), static_cast<std::size_t>(end - buffer.begin()));
}

}  // namespace picoloco::adapters::spotify
