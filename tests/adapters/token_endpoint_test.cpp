// The Spotify token endpoint: the refresh request body, and how replies are
// classified, against the synthesized fixtures in tests/fixtures/spotify/.

#include "adapters/spotify/token_endpoint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/provisioned_config.hpp"
#include "core/secret.hpp"
#include "core/token_manager.hpp"
#include "fakes/fake_upstream_sender.hpp"

namespace picoloco::adapters::spotify {
namespace {

using ClientId = core::Secret<core::ProvisionedConfig::kClientIdCapacity>;
using Kind = core::TokenManager::Reply::Kind;
using RefreshToken = core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>;

// The tokens in token_granted.json and token_granted_rotated.json.
constexpr std::string_view kGrantedAccessToken = "fake-access-token-marker-1";
constexpr std::string_view kRotatedAccessToken = "fake-access-token-marker-2";
constexpr std::string_view kRotatedRefreshToken = "fake-refresh-token-marker-3";

constexpr std::string_view kGrantPrefix = "grant_type=refresh_token&refresh_token=";

std::string fixture(std::string_view name) {
  const std::string path = std::string(PICOLOCO_FIXTURES_DIR) + "/spotify/" + std::string(name);
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

template <typename SecretType>
SecretType secret_of(std::string_view value) {
  SecretType secret;
  EXPECT_TRUE(secret.assign(value));
  return secret;
}

std::string repeat(std::string_view text, std::size_t count) {
  std::string result;
  for (std::size_t i = 0; i < count; ++i) {
    result += text;
  }
  return result;
}

bool all_zero(const RefreshBody& buffer) {
  return std::all_of(buffer.begin(), buffer.end(), [](char c) { return c == '\0'; });
}

// A token reply as parsed from the wire. Its views point into `response`.
struct Parsed {
  Parsed(int status, std::string_view body, std::string_view headers = {})
      : response(status, body, headers), reply(parse_token_reply(response.message())) {
    EXPECT_TRUE(response.parsed());
  }

  tests::HttpResponse response;
  core::TokenManager::Reply reply;
};

Kind kind_of(int status, std::string_view body, std::string_view headers = {}) {
  return Parsed(status, body, headers).reply.kind;
}

// A 200 body with each field given as raw JSON value text; empty omits it.
std::string grant_body(std::string_view access_token, std::string_view token_type,
                       std::string_view expires_in, std::string_view refresh_token = {}) {
  std::string body = "{";
  const auto field = [&body](std::string_view name, std::string_view value) {
    if (!value.empty()) {
      body += (body.size() > 1 ? ",\"" : "\"") + std::string(name) + "\":" + std::string(value);
    }
  };
  field("access_token", access_token);
  field("token_type", token_type);
  field("expires_in", expires_in);
  field("refresh_token", refresh_token);
  return body + "}";
}

TEST(TokenEndpointTest, BodyCarriesOnlyTheGrantTheRefreshTokenAndTheClientId) {
  RefreshBody buffer{};
  const std::string_view body = build_refresh_body(
      secret_of<ClientId>("client-1"), secret_of<RefreshToken>("token-1"), buffer);
  EXPECT_EQ(body, "grant_type=refresh_token&refresh_token=token-1&client_id=client-1");
  EXPECT_EQ(body.data(), buffer.data());
  EXPECT_EQ(body.find("client_secret"), std::string_view::npos);
}

TEST(TokenEndpointTest, BodyUrlEncodesBothValues) {
  RefreshBody buffer{};
  EXPECT_EQ(build_refresh_body(secret_of<ClientId>("a b&c=d"),
                               secret_of<RefreshToken>("x+y/z=~._-"), buffer),
            "grant_type=refresh_token&refresh_token=x%2by%2fz%3d~._-&client_id=a%20b%26c%3dd");
}

TEST(TokenEndpointTest, LongestValuesFitWithEveryByteEscaped) {
  static_assert(kRefreshBodyCapacity >= 1780);
  const std::string token(core::ProvisionedConfig::kRefreshTokenCapacity, '/');
  const std::string client_id(core::ProvisionedConfig::kClientIdCapacity, '+');
  RefreshBody buffer{};

  const std::string_view body = build_refresh_body(secret_of<ClientId>(client_id),
                                                   secret_of<RefreshToken>(token), buffer);
  EXPECT_EQ(body.size(), 1778U);
  EXPECT_EQ(body, std::string(kGrantPrefix) + repeat("%2f", 512) + "&client_id=" + repeat("%2b", 64));

  // An unescaped last byte needs the same room before it.
  const std::string mostly_escaped = std::string(63, '+') + "c";
  EXPECT_EQ(build_refresh_body(secret_of<ClientId>(mostly_escaped), secret_of<RefreshToken>(token),
                               buffer),
            std::string(kGrantPrefix) + repeat("%2f", 512) + "&client_id=" + repeat("%2b", 63) + "c");
}

TEST(TokenEndpointTest, EmptyValueBuildsNoBodyAndLeavesTheBufferZeroed) {
  RefreshBody buffer{};
  buffer.fill('x');
  EXPECT_TRUE(build_refresh_body(ClientId(), secret_of<RefreshToken>("token-1"), buffer).empty());
  EXPECT_TRUE(all_zero(buffer));

  buffer.fill('x');
  EXPECT_TRUE(build_refresh_body(secret_of<ClientId>("client-1"), RefreshToken(), buffer).empty());
  EXPECT_TRUE(all_zero(buffer));
}

TEST(TokenEndpointTest, GrantWithoutRefreshToken) {
  const Parsed parsed(200, fixture("token_granted.json"));
  EXPECT_EQ(parsed.reply.kind, Kind::kGranted);
  EXPECT_EQ(parsed.reply.access_token, kGrantedAccessToken);
  EXPECT_EQ(parsed.reply.expires_in_s, 3600U);
  EXPECT_TRUE(parsed.reply.refresh_token.empty());
}

TEST(TokenEndpointTest, GrantWithRotatedRefreshToken) {
  const Parsed parsed(200, fixture("token_granted_rotated.json"));
  EXPECT_EQ(parsed.reply.kind, Kind::kGranted);
  EXPECT_EQ(parsed.reply.access_token, kRotatedAccessToken);
  EXPECT_EQ(parsed.reply.expires_in_s, 3600U);
  EXPECT_EQ(parsed.reply.refresh_token, kRotatedRefreshToken);
}

TEST(TokenEndpointTest, TokenTypeMustBeBearerInAnyCase) {
  for (const std::string_view type : {R"("bearer")", R"("BEARER")", R"("bEaReR")"}) {
    EXPECT_EQ(kind_of(200, grant_body(R"("a")", type, "3600")), Kind::kGranted) << type;
  }
  for (const std::string_view type : {R"("Bearer2")", R"("MAC")", R"("")", "1", "null", ""}) {
    EXPECT_EQ(kind_of(200, grant_body(R"("a")", type, "3600")), Kind::kFailed) << type;
  }
}

TEST(TokenEndpointTest, GrantNeedsAStringAccessToken) {
  for (const std::string_view access_token : {"", "12", "null", "true", R"(["a"])"}) {
    EXPECT_EQ(kind_of(200, grant_body(access_token, R"("Bearer")", "3600")), Kind::kFailed)
        << access_token;
  }
}

TEST(TokenEndpointTest, ExpiresInMustBeDigitsOnly) {
  for (const std::string_view expires_in : {"", R"("3600")", "3600.0", "-1", "1e3", "true"}) {
    EXPECT_EQ(kind_of(200, grant_body(R"("a")", R"("Bearer")", expires_in)), Kind::kFailed)
        << expires_in;
  }
  // Too large to use, which the TokenManager decides.
  const Parsed huge(200, grant_body(R"("a")", R"("Bearer")", "99999999999999999999"));
  EXPECT_EQ(huge.reply.kind, Kind::kGranted);
  EXPECT_EQ(huge.reply.expires_in_s, std::numeric_limits<std::uint32_t>::max());
}

TEST(TokenEndpointTest, RefreshTokenIsOptionalButAStringWhenPresent) {
  for (const std::string_view refresh_token : {"5", "null", "false"}) {
    EXPECT_EQ(kind_of(200, grant_body(R"("a")", R"("Bearer")", "3600", refresh_token)),
              Kind::kFailed)
        << refresh_token;
  }
  const Parsed empty(200, grant_body(R"("a")", R"("Bearer")", "3600", R"("")"));
  EXPECT_EQ(empty.reply.kind, Kind::kGranted);
  EXPECT_TRUE(empty.reply.refresh_token.empty());
}

TEST(TokenEndpointTest, TokensAreTheRawTextBetweenTheQuotes) {
  const Parsed parsed(200, grant_body(R"("a\"b")", R"("Bearer")", "60", R"("c\/d")"));
  EXPECT_EQ(parsed.reply.kind, Kind::kGranted);
  EXPECT_EQ(parsed.reply.access_token, R"(a\"b)");
  EXPECT_EQ(parsed.reply.refresh_token, R"(c\/d)");
  EXPECT_EQ(parsed.reply.expires_in_s, 60U);
}

TEST(TokenEndpointTest, MalformedGrantFails) {
  for (const std::string_view body :
       {"", "not json", "[]", R"({"access_token":"a","token_type":"Bearer","expires_in":)",
        R"({"access_token":"a","token_type":"Bearer")"}) {
    EXPECT_EQ(kind_of(200, body), Kind::kFailed) << body;
  }
}

TEST(TokenEndpointTest, InvalidGrantIsAClientErrorOtherThanTooManyRequests) {
  const std::string invalid_grant = fixture("token_invalid_grant.json");
  for (const int status : {400, 401, 403, 499}) {
    EXPECT_EQ(kind_of(status, invalid_grant), Kind::kInvalidGrant) << status;
  }
  for (const int status : {200, 302, 500, 503}) {
    EXPECT_EQ(kind_of(status, invalid_grant), Kind::kFailed) << status;
  }
  EXPECT_EQ(kind_of(429, invalid_grant), Kind::kRateLimited);
}

TEST(TokenEndpointTest, OtherClientErrorsFail) {
  EXPECT_EQ(kind_of(400, fixture("token_invalid_client.json")), Kind::kFailed);
  EXPECT_EQ(kind_of(400, R"({"error":"invalid_request","error_description":"invalid_grant"})"),
            Kind::kFailed);
  EXPECT_EQ(kind_of(400, R"({"error":{"code":"invalid_grant"}})"), Kind::kFailed);
  EXPECT_EQ(kind_of(400, ""), Kind::kFailed);
}

TEST(TokenEndpointTest, AnyRateLimitIsRateLimitedWithARetryAfterOfOneToNineDigitsOrNone) {
  struct Usable {
    std::string_view header;
    std::uint32_t seconds;
  };
  for (const Usable& usable : {Usable{"120", 120}, Usable{"0", 0}, Usable{"123456789", 123456789}}) {
    const Parsed parsed(429, "", "Retry-After: " + std::string(usable.header) + "\r\n");
    EXPECT_EQ(parsed.reply.kind, Kind::kRateLimited) << usable.header;
    EXPECT_EQ(parsed.reply.retry_after_s, usable.seconds) << usable.header;
  }
  for (const std::string_view header :
       {"1234567890", "", "12s", "-1", "1.5", "Wed, 21 Oct 2026 07:28:00 GMT"}) {
    const Parsed parsed(429, "", "Retry-After: " + std::string(header) + "\r\n");
    EXPECT_EQ(parsed.reply.kind, Kind::kRateLimited) << header;
    EXPECT_EQ(parsed.reply.retry_after_s, std::nullopt) << header;
  }
  const Parsed without(429, fixture("token_granted.json"));
  EXPECT_EQ(without.reply.kind, Kind::kRateLimited);
  EXPECT_EQ(without.reply.retry_after_s, std::nullopt);
  EXPECT_TRUE(without.reply.access_token.empty()) << "its body is never read";
}

TEST(TokenEndpointTest, ServerErrorsFail) {
  for (const int status : {500, 502, 503}) {
    EXPECT_EQ(kind_of(status, fixture("token_granted.json"), "Retry-After: 5\r\n"), Kind::kFailed)
        << status;
  }
}

}  // namespace
}  // namespace picoloco::adapters::spotify
