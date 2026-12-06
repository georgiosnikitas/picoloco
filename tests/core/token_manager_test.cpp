#include "core/token_manager.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/provisioned_config.hpp"

namespace picoloco::core {
namespace {

using Kind = TokenManager::Reply::Kind;
using Renewal = TokenManager::Renewal;

constexpr std::string_view kRefresh = "refresh-1";
constexpr std::string_view kRotated = "refresh-2";
constexpr std::string_view kAccess = "access-1";
constexpr std::uint64_t kHourMs = 3600ULL * 1000;

ProvisionedConfig complete_config() {
  ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("ssid"));
  EXPECT_TRUE(config.wifi_password.assign("password"));
  EXPECT_TRUE(config.client_id.assign("client"));
  EXPECT_TRUE(config.refresh_token.assign(kRefresh));
  return config;
}

TokenManager::Reply granted(std::string_view access_token, std::uint32_t expires_in_s,
                            std::string_view refresh_token = {}) {
  TokenManager::Reply reply;
  reply.kind = Kind::kGranted;
  reply.access_token = access_token;
  reply.expires_in_s = expires_in_s;
  reply.refresh_token = refresh_token;
  return reply;
}

TokenManager::Reply of_kind(Kind kind) {
  TokenManager::Reply reply;
  reply.kind = kind;
  return reply;
}

// A 429 with a usable Retry-After of `retry_after_s`, or none.
TokenManager::Reply rate_limited(std::optional<std::uint32_t> retry_after_s) {
  TokenManager::Reply reply = of_kind(Kind::kRateLimited);
  reply.retry_after_s = retry_after_s;
  return reply;
}

// One renewal attempt, sent and answered at `now_ms`.
Renewal renew(TokenManager& tokens, const TokenManager::Reply& reply, std::uint64_t now_ms,
              std::uint32_t random = 0) {
  tokens.refresh_started(now_ms);
  return tokens.refresh_finished(reply, now_ms, random);
}

TEST(TokenManagerTest, HoldsTheRefreshTokenOnlyWhenTheConfigIsComplete) {
  ProvisionedConfig incomplete = complete_config();
  ASSERT_TRUE(incomplete.wifi_password.assign(""));
  const TokenManager without(incomplete);
  EXPECT_TRUE(without.refresh_token().empty());
  EXPECT_FALSE(without.refresh_due(0));
  EXPECT_FALSE(without.refresh_due(10 * kHourMs));

  const TokenManager with(complete_config());
  EXPECT_TRUE(with.refresh_token().matches(kRefresh));
  EXPECT_TRUE(with.access_token().empty());
  EXPECT_TRUE(with.refresh_due(0));
  EXPECT_FALSE(with.authorized(0));
  EXPECT_FALSE(with.auth_expired());
}

TEST(TokenManagerTest, GrantAuthorizesUntilExpiryAndRenewsFiveMinutesEarly) {
  TokenManager tokens(complete_config());
  tokens.refresh_started(1000);
  // The lifetime counts from the send, not from the reply.
  ASSERT_EQ(tokens.refresh_finished(granted(kAccess, 3600), 6000, 0), Renewal::kRenewed);
  EXPECT_TRUE(tokens.access_token().matches(kAccess));
  EXPECT_TRUE(tokens.refresh_token().matches(kRefresh));
  EXPECT_FALSE(tokens.persist_due());

  EXPECT_FALSE(tokens.refresh_due(1000 + 3300 * 1000 - 1));
  EXPECT_TRUE(tokens.refresh_due(1000 + 3300 * 1000));
  EXPECT_TRUE(tokens.authorized(1000 + kHourMs - 1));
  EXPECT_FALSE(tokens.authorized(1000 + kHourMs));
}

TEST(TokenManagerTest, ShortLifetimesRenewHalfwayThrough) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 60), 0), Renewal::kRenewed);
  EXPECT_FALSE(tokens.refresh_due(29999));
  EXPECT_TRUE(tokens.refresh_due(30000));
  EXPECT_TRUE(tokens.authorized(59999));
  EXPECT_FALSE(tokens.authorized(60000));

  ASSERT_EQ(renew(tokens, granted(kAccess, 500), 100000), Renewal::kRenewed);
  EXPECT_FALSE(tokens.refresh_due(100000 + 250000 - 1));  // max(500 - 300, 500 / 2) = 250 s
  EXPECT_TRUE(tokens.refresh_due(100000 + 250000));
}

TEST(TokenManagerTest, LifetimesFromOneMinuteToOneDayAreUsable) {
  for (const std::uint32_t expires_in_s : {60U, 86400U}) {
    TokenManager tokens(complete_config());
    EXPECT_EQ(renew(tokens, granted(kAccess, expires_in_s), 0), Renewal::kRenewed) << expires_in_s;
  }
  for (const std::uint32_t expires_in_s : {0U, 59U, 86401U, 4294967295U}) {
    TokenManager tokens(complete_config());
    EXPECT_EQ(renew(tokens, granted(kAccess, expires_in_s), 0), Renewal::kFailed) << expires_in_s;
    EXPECT_TRUE(tokens.access_token().empty());
  }
}

TEST(TokenManagerTest, TokensMustBeVisibleAsciiWithoutQuotesOrBackslashes) {
  const std::string bad_access_tokens[] = {
      "",     "a b",       "a\"b",           "a\\b",          "a\x7f" "b",
      "a\tb", "a\r\nb",    std::string("a\0b", 3), "caf\xc3\xa9", std::string(1025, 'a'),
  };
  for (const std::string& bad : bad_access_tokens) {
    TokenManager tokens(complete_config());
    EXPECT_EQ(renew(tokens, granted(bad, 3600, kRotated), 0), Renewal::kFailed) << bad;
    EXPECT_TRUE(tokens.access_token().empty());
    EXPECT_TRUE(tokens.refresh_token().matches(kRefresh));
    EXPECT_FALSE(tokens.persist_due());
  }
  const std::string bad_refresh_tokens[] = {"x y", "x\"y", "x\\y", std::string(513, 'r')};
  for (const std::string& bad : bad_refresh_tokens) {
    TokenManager tokens(complete_config());
    EXPECT_EQ(renew(tokens, granted(kAccess, 3600, bad), 0), Renewal::kFailed) << bad;
    EXPECT_TRUE(tokens.access_token().empty());
    EXPECT_TRUE(tokens.refresh_token().matches(kRefresh));
  }

  TokenManager tokens(complete_config());
  const std::string longest_access(1024, '~');
  const std::string longest_refresh(512, '!');
  ASSERT_EQ(renew(tokens, granted(longest_access, 3600, longest_refresh), 0), Renewal::kRenewed);
  EXPECT_TRUE(tokens.access_token().matches(longest_access));
  EXPECT_TRUE(tokens.refresh_token().matches(longest_refresh));
}

TEST(TokenManagerTest, RotatedRefreshTokenIsAdoptedAndSavedOnce) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600, kRotated), 0), Renewal::kRenewed);
  EXPECT_TRUE(tokens.refresh_token().matches(kRotated));
  ASSERT_TRUE(tokens.persist_due());
  tokens.persist_finished(true);
  EXPECT_FALSE(tokens.persist_due());

  ASSERT_EQ(renew(tokens, granted(kAccess, 3600, kRotated), kHourMs), Renewal::kRenewed);
  EXPECT_FALSE(tokens.persist_due());
}

TEST(TokenManagerTest, SameOrOmittedRefreshTokenNeedsNoSave) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600, kRefresh), 0), Renewal::kRenewed);
  EXPECT_FALSE(tokens.persist_due());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), kHourMs), Renewal::kRenewed);
  EXPECT_FALSE(tokens.persist_due());
  EXPECT_TRUE(tokens.refresh_token().matches(kRefresh));
}

TEST(TokenManagerTest, FailedSaveKeepsTheNewTokenAndIsRetriedAfterTheNextRenewal) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600, kRotated), 0), Renewal::kRenewed);
  ASSERT_TRUE(tokens.persist_due());
  tokens.persist_finished(false);
  EXPECT_FALSE(tokens.persist_due());
  EXPECT_TRUE(tokens.refresh_token().matches(kRotated));

  // A failed renewal does not ask again; the next successful one does.
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), kHourMs), Renewal::kFailed);
  EXPECT_FALSE(tokens.persist_due());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 2 * kHourMs), Renewal::kRenewed);
  ASSERT_TRUE(tokens.persist_due());
  tokens.persist_finished(true);

  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 3 * kHourMs), Renewal::kRenewed);
  EXPECT_FALSE(tokens.persist_due());
}

TEST(TokenManagerTest, InvalidGrantWipesBothTokensAndLatchesForTheBoot) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600, kRotated), 0), Renewal::kRenewed);
  ASSERT_TRUE(tokens.persist_due());

  ASSERT_EQ(renew(tokens, of_kind(Kind::kInvalidGrant), 1000), Renewal::kAuthExpired);
  EXPECT_TRUE(tokens.auth_expired());
  EXPECT_TRUE(tokens.access_token().empty());
  EXPECT_TRUE(tokens.refresh_token().empty());
  EXPECT_FALSE(tokens.persist_due());
  EXPECT_FALSE(tokens.authorized(1000));
  EXPECT_FALSE(tokens.refresh_due(1000));
  EXPECT_FALSE(tokens.refresh_due(100 * kHourMs));

  // Nothing revives it during this boot.
  EXPECT_EQ(renew(tokens, granted(kAccess, 3600, kRotated), 2000), Renewal::kAuthExpired);
  EXPECT_TRUE(tokens.access_token().empty());
  EXPECT_TRUE(tokens.refresh_token().empty());
  EXPECT_FALSE(tokens.persist_due());
  EXPECT_TRUE(tokens.auth_expired());
}

TEST(TokenManagerTest, FailureBacksOffAndKeepsAStillValidAccessToken) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 0), Renewal::kRenewed);
  const std::uint64_t due = 3300 * 1000;
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), due), Renewal::kFailed);
  EXPECT_TRUE(tokens.access_token().matches(kAccess));
  EXPECT_TRUE(tokens.authorized(due));
  EXPECT_FALSE(tokens.refresh_due(due + 999));  // The first failure waits exactly 1 s.
  EXPECT_TRUE(tokens.refresh_due(due + 1000));
}

TEST(TokenManagerTest, RetryWaitsCountFromTheReplyNotTheSend) {
  TokenManager tokens(complete_config());
  tokens.refresh_started(0);
  ASSERT_EQ(tokens.refresh_finished(of_kind(Kind::kFailed), 10000, 0), Renewal::kFailed);
  EXPECT_FALSE(tokens.refresh_due(10999));  // The first failure waits exactly 1 s.
  EXPECT_TRUE(tokens.refresh_due(11000));

  tokens.refresh_started(20000);
  ASSERT_EQ(tokens.refresh_finished(rate_limited(2), 25000, 0), Renewal::kRateLimited);
  EXPECT_FALSE(tokens.refresh_due(26999));
  EXPECT_TRUE(tokens.refresh_due(27000));
}

TEST(TokenManagerTest, SuccessResetsTheBackoff) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 0), Renewal::kFailed);     // 1 s
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 1000), Renewal::kFailed);  // [1 s, 2 s]
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 2000), Renewal::kFailed);  // [2 s, 4 s]
  EXPECT_FALSE(tokens.refresh_due(3999));
  EXPECT_TRUE(tokens.refresh_due(4000));

  ASSERT_EQ(renew(tokens, granted(kAccess, 60), 4000), Renewal::kRenewed);
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 34000), Renewal::kFailed);
  EXPECT_FALSE(tokens.refresh_due(34999));
  EXPECT_TRUE(tokens.refresh_due(35000));
}

TEST(TokenManagerTest, RateLimitWaitsRetryAfterInsteadOfTheBackoff) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 0), Renewal::kFailed);
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 1000), Renewal::kFailed);

  ASSERT_EQ(renew(tokens, rate_limited(120), 5000), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_after_s(), 120U);
  EXPECT_FALSE(tokens.refresh_due(5000 + 120 * 1000 - 1));
  EXPECT_TRUE(tokens.refresh_due(5000 + 120 * 1000));

  // The Backoff resumes where it was: the third failure waits [2 s, 4 s].
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 200000), Renewal::kFailed);
  EXPECT_FALSE(tokens.refresh_due(201999));
  EXPECT_TRUE(tokens.refresh_due(202000));
}

TEST(TokenManagerTest, RetryAfterIsClampedToOneSecondToOneDay) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, rate_limited(0), 0), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_after_s(), 1U);
  EXPECT_FALSE(tokens.refresh_due(999));
  EXPECT_TRUE(tokens.refresh_due(1000));

  ASSERT_EQ(renew(tokens, rate_limited(999999999), 1000), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_after_s(), 86400U);
  EXPECT_FALSE(tokens.refresh_due(1000 + 24 * kHourMs - 1));
  EXPECT_TRUE(tokens.refresh_due(1000 + 24 * kHourMs));
}

TEST(TokenManagerTest, RateLimitKeepsAStillValidAccessToken) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 0), Renewal::kRenewed);
  ASSERT_EQ(renew(tokens, rate_limited(30), 3300 * 1000), Renewal::kRateLimited);
  EXPECT_TRUE(tokens.access_token().matches(kAccess));
  EXPECT_TRUE(tokens.authorized(3300 * 1000));
}

TEST(TokenManagerTest, RateLimitWithoutARetryAfterWaitsABackoffDelay) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 0), Renewal::kRenewed);
  const std::uint64_t due = 3300 * 1000;
  // The first waits exactly 1 s.
  ASSERT_EQ(renew(tokens, rate_limited(std::nullopt), due), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_after_s(), 1U);
  EXPECT_FALSE(tokens.refresh_due(due + 999));
  EXPECT_TRUE(tokens.refresh_due(due + 1000));
  EXPECT_TRUE(tokens.authorized(due + 1000)) << "the access token stays in use";

  // The second draws from [1 s, 2 s]; its wait is reported rounded up.
  ASSERT_EQ(renew(tokens, rate_limited(std::nullopt), due + 1000, 500), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_after_s(), 2U);
  EXPECT_FALSE(tokens.refresh_due(due + 2499));
  EXPECT_TRUE(tokens.refresh_due(due + 2500));

  // Both count as failures: the next one is the third, which waits [2 s, 4 s].
  EXPECT_EQ(tokens.retry_state().failures, 2U);
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), due + 2500), Renewal::kFailed);
  EXPECT_FALSE(tokens.refresh_due(due + 4499));
  EXPECT_TRUE(tokens.refresh_due(due + 4500));
}

TEST(TokenManagerTest, RetryStateIsTheBackoffFailuresAndWhenTheNextRenewalMayGo) {
  TokenManager tokens(complete_config());
  EXPECT_EQ(tokens.retry_state().failures, 0U);
  EXPECT_EQ(tokens.retry_state().next_attempt_ms, 0U);
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 1000), Renewal::kFailed);
  ASSERT_EQ(renew(tokens, of_kind(Kind::kFailed), 2000), Renewal::kFailed);
  EXPECT_EQ(tokens.retry_state().failures, 2U);
  EXPECT_EQ(tokens.retry_state().next_attempt_ms, 3000U);

  // A Retry-After waits without counting.
  ASSERT_EQ(renew(tokens, rate_limited(30), 3000), Renewal::kRateLimited);
  EXPECT_EQ(tokens.retry_state().failures, 2U);
  EXPECT_EQ(tokens.retry_state().next_attempt_ms, 33000U);

  // A grant resets both.
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 33000), Renewal::kRenewed);
  EXPECT_EQ(tokens.retry_state().failures, 0U);
  EXPECT_EQ(tokens.retry_state().next_attempt_ms, 0U);
}

TEST(TokenManagerTest, RejectedAccessTokenIsDroppedAndARenewalIsDue) {
  TokenManager tokens(complete_config());
  ASSERT_EQ(renew(tokens, granted(kAccess, 3600), 0), Renewal::kRenewed);
  ASSERT_FALSE(tokens.refresh_due(1000));
  tokens.access_token_rejected();
  EXPECT_TRUE(tokens.access_token().empty());
  EXPECT_FALSE(tokens.authorized(1000));
  EXPECT_TRUE(tokens.refresh_due(1000));
  EXPECT_TRUE(tokens.refresh_token().matches(kRefresh));
}

}  // namespace
}  // namespace picoloco::core
