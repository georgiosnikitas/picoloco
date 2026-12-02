#include "adapters/spotify/token_endpoint.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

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
constexpr std::size_t kMaxRetryAfterDigits = 9;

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

std::string_view view_of(struct mg_str text) {
  return text.buf == nullptr ? std::string_view() : std::string_view(text.buf, text.len);
}

// The text between the quotes of a JSON string token, escapes and all, or
// nullopt for any other token.
std::optional<std::string_view> string_text(std::string_view token) {
  if (token.size() < 2 || token.front() != '"' || token.back() != '"') {
    return std::nullopt;
  }
  return token.substr(1, token.size() - 2);
}

std::string_view json_token(struct mg_str json, const char* path) {
  return view_of(mg_json_get_tok(json, path));
}

// 1 to `max_digits` decimal digits; values past UINT32_MAX saturate.
std::optional<std::uint32_t> parse_digits(std::string_view text, std::size_t max_digits) {
  if (text.empty() || text.size() > max_digits) {
    return std::nullopt;
  }
  constexpr std::uint64_t kMax = std::numeric_limits<std::uint32_t>::max();
  std::uint64_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    value = std::min(value * 10 + static_cast<std::uint64_t>(c - '0'), kMax);
  }
  return static_cast<std::uint32_t>(value);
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
    // mg_http_get_header() takes a non-const message but only reads it.
    const struct mg_str* retry_after =
        mg_http_get_header(const_cast<mg_http_message*>(&response), "Retry-After");
    const std::optional<std::uint32_t> wait =
        retry_after == nullptr ? std::nullopt
                               : parse_digits(view_of(*retry_after), kMaxRetryAfterDigits);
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
