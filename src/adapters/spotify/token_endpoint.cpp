#include "adapters/spotify/token_endpoint.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

#include "adapters/spotify/json_text.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Kind = core::TokenManager::Reply::Kind;

constexpr std::string_view kGrantField = "grant_type=refresh_token&refresh_token=";
constexpr std::string_view kClientIdField = "&client_id=";
// mg_url_encode() needs at least 5 bytes free before each input byte, so 2 are
// left past the last escape.
constexpr std::size_t kUrlEncodeHeadroom = 2;
constexpr std::size_t kEscapedSize = 3;  // "%XX"
static_assert(kRefreshBodyCapacity >=
                  kGrantField.size() +
                      kEscapedSize * core::ProvisionedConfig::kRefreshTokenCapacity +
                      kClientIdField.size() +
                      kEscapedSize * core::ProvisionedConfig::kClientIdCapacity + kUrlEncodeHeadroom,
              "the body buffer must fit both values with every byte escaped");

constexpr int kOk = 200;
constexpr int kTooManyRequests = 429;

bool append(std::string_view text, RefreshBody& buffer, std::size_t& length) {
  if (text.size() > buffer.size() - length) {
    return false;
  }
  std::copy(text.begin(), text.end(), buffer.begin() + static_cast<std::ptrdiff_t>(length));
  length += text.size();
  return true;
}

// mg_url_encode() returns 0 for an empty value and for one that does not fit.
bool append_encoded(std::string_view value, RefreshBody& buffer, std::size_t& length) {
  const std::size_t written =
      mg_url_encode(value.data(), value.size(), buffer.data() + length, buffer.size() - length);
  length += written;
  return written != 0;
}

core::TokenManager::Reply parse_grant(struct mg_str body) {
  core::TokenManager::Reply reply;
  const std::optional<std::string_view> access_token =
      string_text(json_token(body, "$.access_token"));
  const std::optional<std::string_view> token_type = string_text(json_token(body, "$.token_type"));
  const std::optional<std::uint32_t> expires_in =
      parse_digits(json_token(body, "$.expires_in"), std::numeric_limits<std::size_t>::max());
  // Optional, but a string when present.
  const std::string_view refresh_token = json_token(body, "$.refresh_token");
  const std::optional<std::string_view> refresh_text = string_text(refresh_token);
  if (!access_token || !token_type || !expires_in || (!refresh_token.empty() && !refresh_text) ||
      mg_strcasecmp(mg_str_n(token_type->data(), token_type->size()), mg_str("Bearer")) != 0) {
    return reply;
  }
  reply.kind = Kind::kGranted;
  reply.access_token = *access_token;
  reply.expires_in_s = *expires_in;
  reply.refresh_token = refresh_text.value_or(std::string_view());
  return reply;
}

}  // namespace

std::string_view build_refresh_body(
    const core::Secret<core::ProvisionedConfig::kClientIdCapacity>& client_id,
    const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token,
    RefreshBody& buffer) {
  std::size_t length = 0;
  if (append(kGrantField, buffer, length) &&
      append_encoded(refresh_token.expose(), buffer, length) &&
      append(kClientIdField, buffer, length) && append_encoded(client_id.expose(), buffer, length)) {
    return std::string_view(buffer.data(), length);
  }
  buffer.fill('\0');
  return {};
}

core::TokenManager::Reply parse_token_reply(const mg_http_message& response) {
  core::TokenManager::Reply reply;
  const int status = mg_http_status(&response);
  if (status == kOk) {
    return parse_grant(response.body);
  }
  if (status == kTooManyRequests) {
    const std::optional<std::uint32_t> wait = retry_after_s(response);
    if (wait) {
      reply.kind = Kind::kRateLimited;
      reply.retry_after_s = *wait;
    }
    return reply;
  }
  if (status >= 400 && status < 500 &&
      string_text(json_token(response.body, "$.error")) == "invalid_grant") {
    reply.kind = Kind::kInvalidGrant;
  }
  return reply;
}

}  // namespace picoloco::adapters::spotify
