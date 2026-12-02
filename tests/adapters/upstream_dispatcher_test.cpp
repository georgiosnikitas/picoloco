// The renewal dispatcher against a fake sender and writer: what it sends, when
// it saves, and exactly what it prints. The tokens and the client ID are
// marker values, and every test checks that stdout holds only the fixed lines
// and never a marker or any part of a reply body.

#include "adapters/spotify/upstream_dispatcher.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <ostream>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/provisioned_config.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_scheduler.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_config_store.hpp"
#include "fakes/fake_config_writer.hpp"
#include "fakes/fake_upstream_sender.hpp"
#include "mongoose.h"

namespace picoloco::adapters::spotify {
namespace {

using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using Next = core::UpstreamScheduler::Next;
using SendResult = UpstreamSender::SendResult;

constexpr std::string_view kClientId = "client-id-marker-0";
constexpr std::string_view kRefreshToken = "refresh-token-marker-0";
// The tokens in token_granted.json and token_granted_rotated.json.
constexpr std::string_view kGrantedAccessToken = "fake-access-token-marker-1";
constexpr std::string_view kRotatedAccessToken = "fake-access-token-marker-2";
constexpr std::string_view kRotatedRefreshToken = "fake-refresh-token-marker-3";
constexpr std::string_view kMarkers[] = {kClientId, kRefreshToken, kGrantedAccessToken,
                                         kRotatedAccessToken, kRotatedRefreshToken};
// Text that appears only in reply bodies.
constexpr std::string_view kBodyFragments[] = {"{",       "\"",      "<",       "Bearer", "scope",
                                               "invalid", "Invalid", "revoked", "error"};

// A grant of 3600 s is renewed 300 s early.
constexpr std::uint64_t kRenewAfterMs = 3300 * 1000;
constexpr std::uint64_t kDayMs = 24ULL * 3600 * 1000;

constexpr std::string_view kRenewed = "picoloco: spotify token renewed\n";
constexpr std::string_view kExpired =
    "picoloco: spotify authorization expired; reprovision the Pico\n";
constexpr std::string_view kSaved = "picoloco: refresh token saved\n";
constexpr std::string_view kSaveFailed = "picoloco: refresh token save failed\n";

std::string failed(std::string_view reason) {
  return "picoloco: spotify token renewal failed reason=" + std::string(reason) + "\n";
}

std::string rate_limited(std::uint32_t retry_after_s) {
  return "picoloco: spotify token renewal rate limited retry_after_s=" +
         std::to_string(retry_after_s) + "\n";
}

// The only lines renewal prints (Design Notes).
bool is_fixed_line(const std::string& line) {
  static const std::regex kFixedLines(
      "picoloco: (spotify token renewed"
      "|spotify token renewal failed reason=(timeout|connection|http_[0-9]+|unusable_reply)"
      "|spotify token renewal rate limited retry_after_s=[0-9]+"
      "|spotify authorization expired; reprovision the Pico"
      "|refresh token saved"
      "|refresh token save failed)");
  return std::regex_match(line, kFixedLines);
}

std::string fixture(std::string_view name) {
  const std::string path = std::string(PICOLOCO_FIXTURES_DIR) + "/spotify/" + std::string(name);
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

core::ProvisionedConfig complete_config() {
  core::ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("ssid"));
  EXPECT_TRUE(config.wifi_password.assign("password"));
  EXPECT_TRUE(config.client_id.assign(kClientId));
  EXPECT_TRUE(config.refresh_token.assign(kRefreshToken));
  return config;
}

bool all_zero(std::string_view bytes) {
  return std::all_of(bytes.begin(), bytes.end(), [](char c) { return c == '\0'; });
}

class UpstreamDispatcherTest : public ::testing::Test {
 protected:
  UpstreamDispatcherTest() {
    mg_log_set(MG_LL_NONE);
    store_.set_config(complete_config());
  }

  void TearDown() override {
    std::istringstream lines(printed_);
    for (std::string line; std::getline(lines, line);) {
      EXPECT_TRUE(is_fixed_line(line)) << line;
    }
    for (const std::string_view text : kMarkers) {
      EXPECT_EQ(printed_.find(text), std::string::npos) << "printed a marker";
    }
    for (const std::string_view text : kBodyFragments) {
      EXPECT_EQ(printed_.find(text), std::string::npos) << "printed body text: " << text;
    }
  }

  // Runs `action` and returns what it printed on stdout.
  template <typename Action>
  std::string capture(Action action) {
    testing::internal::CaptureStdout();
    action();
    std::fflush(stdout);
    std::string output = testing::internal::GetCapturedStdout();
    printed_ += output;
    return output;
  }

  // One main-loop pass at `now_ms`.
  std::string poll(std::uint64_t now_ms, bool upstream_ready = true) {
    clock_.set(now_ms);
    return capture([&] { dispatcher_.poll(upstream_ready); });
  }

  // Answers the request in flight at `now_ms`. The callback must not save.
  std::string respond(std::uint64_t now_ms, int status, std::string_view body,
                      std::string_view headers = {}) {
    clock_.set(now_ms);
    EXPECT_TRUE(sender_.awaiting_callback());
    const int saves = writer_.calls;
    std::string output = capture([&] { sender_.respond(status, body, headers); });
    EXPECT_EQ(writer_.calls, saves) << "saved from a callback";
    return output;
  }

  // Ends the request in flight at `now_ms` without a response.
  std::string fail(std::uint64_t now_ms, Failure failure) {
    clock_.set(now_ms);
    EXPECT_TRUE(sender_.awaiting_callback());
    const int saves = writer_.calls;
    std::string output = capture([&] { sender_.fail(failure); });
    EXPECT_EQ(writer_.calls, saves) << "saved from a callback";
    return output;
  }

  // Sends the renewal due at `now_ms` and grants it with token_granted.json.
  void grant(std::uint64_t now_ms) {
    const int sends = sender_.sends;
    ASSERT_EQ(poll(now_ms), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    ASSERT_EQ(respond(now_ms, 200, fixture("token_granted.json")), kRenewed);
  }

  tests::FakeClock clock_;
  tests::FakeConfigStore store_;
  tests::FakeConfigWriter writer_;
  tests::FakeUpstreamSender sender_;
  core::TokenManager tokens_{complete_config()};
  core::UpstreamScheduler scheduler_{tokens_};
  UpstreamDispatcher dispatcher_{sender_, scheduler_, tokens_, store_, writer_, clock_};
  std::string printed_;
};

TEST_F(UpstreamDispatcherTest, FirstRenewalPostsTheRefreshGrantWithoutASecret) {
  EXPECT_EQ(poll(0), "");
  ASSERT_EQ(sender_.sends, 1);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(sender_.last_method, "POST");
  EXPECT_EQ(sender_.last_target, "/api/token");
  EXPECT_EQ(sender_.last_headers, "Content-Type: application/x-www-form-urlencoded\r\n");
  EXPECT_EQ(sender_.last_body,
            "grant_type=refresh_token&refresh_token=refresh-token-marker-0"
            "&client_id=client-id-marker-0");
  EXPECT_EQ(sender_.last_body.find("client_secret"), std::string::npos);
  EXPECT_EQ(sender_.last_headers.find("client_secret"), std::string::npos);
  EXPECT_TRUE(all_zero(sender_.last_body_view)) << "the body outlived send()";

  EXPECT_EQ(respond(0, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));
  EXPECT_TRUE(tokens_.authorized(0));
  EXPECT_EQ(poll(10), "");
  EXPECT_EQ(sender_.sends, 1);
  EXPECT_EQ(writer_.calls, 0);
}

TEST_F(UpstreamDispatcherTest, OnlyOneRenewalIsInFlight) {
  ASSERT_EQ(poll(0), "");
  ASSERT_TRUE(sender_.awaiting_callback());
  EXPECT_EQ(poll(10), "");
  EXPECT_EQ(poll(kDayMs), "");
  EXPECT_EQ(sender_.sends, 1);
}

TEST_F(UpstreamDispatcherTest, RenewsFiveMinutesBeforeTheAccessTokenExpires) {
  ASSERT_EQ(poll(1000), "");
  // The lifetime counts from the send, not from the reply.
  ASSERT_EQ(respond(4000, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_EQ(poll(1000 + kRenewAfterMs - 1), "");
  EXPECT_EQ(sender_.sends, 1);
  EXPECT_EQ(poll(1000 + kRenewAfterMs), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_TRUE(tokens_.authorized(1000 + kRenewAfterMs));
}

TEST_F(UpstreamDispatcherTest, SendsNothingUntilUpstreamIsReady) {
  EXPECT_EQ(poll(0, false), "");
  EXPECT_EQ(poll(kDayMs, false), "");
  EXPECT_EQ(sender_.sends, 0);
  EXPECT_EQ(poll(kDayMs + 10), "");
  EXPECT_EQ(sender_.sends, 1);
}

TEST_F(UpstreamDispatcherTest, SendsNothingWithAnIncompleteConfig) {
  core::ProvisionedConfig incomplete = complete_config();
  ASSERT_TRUE(incomplete.client_id.assign(""));
  store_.set_config(incomplete);
  core::TokenManager tokens(incomplete);
  core::UpstreamScheduler scheduler(tokens);
  UpstreamDispatcher dispatcher(sender_, scheduler, tokens, store_, writer_, clock_);
  for (const std::uint64_t now_ms : {std::uint64_t{0}, std::uint64_t{1000}, kDayMs}) {
    clock_.set(now_ms);
    EXPECT_EQ(capture([&] { dispatcher.poll(true); }), "");
  }
  EXPECT_EQ(sender_.sends, 0);
}

TEST_F(UpstreamDispatcherTest, RotatedRefreshTokenIsSavedOnceByTheNextPoll) {
  ASSERT_EQ(poll(0), "");
  EXPECT_EQ(respond(0, 200, fixture("token_granted_rotated.json")), kRenewed);
  EXPECT_TRUE(tokens_.access_token().matches(kRotatedAccessToken));
  EXPECT_TRUE(tokens_.refresh_token().matches(kRotatedRefreshToken));

  // Saving needs no network.
  EXPECT_EQ(poll(10, false), kSaved);
  EXPECT_EQ(writer_.calls, 1);
  EXPECT_EQ(writer_.last_token, kRotatedRefreshToken);
  EXPECT_EQ(poll(20), "");
  EXPECT_EQ(writer_.calls, 1);

  // The next renewal sends the rotated token.
  EXPECT_EQ(poll(kRenewAfterMs), "");
  EXPECT_EQ(sender_.last_body,
            "grant_type=refresh_token&refresh_token=fake-refresh-token-marker-3"
            "&client_id=client-id-marker-0");
}

TEST_F(UpstreamDispatcherTest, FailedSaveKeepsTheRotatedTokenAndSavesAfterTheNextRenewal) {
  writer_.succeed = false;
  ASSERT_EQ(poll(0), "");
  ASSERT_EQ(respond(0, 200, fixture("token_granted_rotated.json")), kRenewed);
  EXPECT_EQ(poll(10), kSaveFailed);
  EXPECT_TRUE(tokens_.refresh_token().matches(kRotatedRefreshToken));
  EXPECT_EQ(poll(20), "");
  EXPECT_EQ(writer_.calls, 1);

  // A failed renewal does not save again; the next successful one does, even
  // when Spotify omits the refresh token.
  ASSERT_EQ(poll(kRenewAfterMs), "");
  EXPECT_NE(sender_.last_body.find(kRotatedRefreshToken), std::string::npos);
  ASSERT_EQ(fail(kRenewAfterMs, Failure::kTimeout), failed("timeout"));
  EXPECT_EQ(poll(kRenewAfterMs + 10), "");
  EXPECT_EQ(writer_.calls, 1);

  writer_.succeed = true;
  ASSERT_EQ(poll(kRenewAfterMs + 1000), "");
  ASSERT_EQ(respond(kRenewAfterMs + 1000, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_EQ(poll(kRenewAfterMs + 1010), kSaved);
  EXPECT_EQ(writer_.calls, 2);
  EXPECT_EQ(writer_.last_token, kRotatedRefreshToken);
  EXPECT_EQ(poll(kRenewAfterMs + 1020), "");
  EXPECT_EQ(writer_.calls, 2);
}

TEST_F(UpstreamDispatcherTest, SameOrOmittedRefreshTokenIsNotSaved) {
  grant(0);
  EXPECT_EQ(poll(10), "");

  ASSERT_EQ(poll(kRenewAfterMs), "");
  EXPECT_EQ(respond(kRenewAfterMs, 200,
                    R"({"access_token":"fake-access-token-marker-1","token_type":"Bearer",)"
                    R"("expires_in":3600,"refresh_token":"refresh-token-marker-0"})"),
            kRenewed);
  EXPECT_EQ(poll(kRenewAfterMs + 10), "");
  EXPECT_EQ(writer_.calls, 0);
  EXPECT_TRUE(tokens_.refresh_token().matches(kRefreshToken));
}

TEST_F(UpstreamDispatcherTest, InvalidGrantLatchesAndNothingMoreIsSentOrSaved) {
  writer_.succeed = false;
  ASSERT_EQ(poll(0), "");
  ASSERT_EQ(respond(0, 200, fixture("token_granted_rotated.json")), kRenewed);
  ASSERT_EQ(poll(10), kSaveFailed);

  ASSERT_EQ(poll(kRenewAfterMs), "");
  EXPECT_EQ(respond(kRenewAfterMs, 400, fixture("token_invalid_grant.json")), kExpired);
  EXPECT_TRUE(tokens_.auth_expired());
  EXPECT_TRUE(tokens_.access_token().empty());
  EXPECT_TRUE(tokens_.refresh_token().empty());

  // The line is not repeated, and the unsaved rotated token is dropped too.
  for (const std::uint64_t now_ms : {kRenewAfterMs + 10, kRenewAfterMs + 60 * 1000, 2 * kDayMs}) {
    EXPECT_EQ(poll(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(writer_.calls, 1);
}

TEST_F(UpstreamDispatcherTest, RestartAfterTheLatchTriesTheStoredTokenOnceMore) {
  ASSERT_EQ(poll(0), "");
  ASSERT_EQ(respond(0, 400, fixture("token_invalid_grant.json")), kExpired);
  // The latch is not saved, so the stored token is untouched.
  EXPECT_EQ(writer_.calls, 0);
  ASSERT_TRUE(store_.config().refresh_token.matches(kRefreshToken));

  // A same-generation restart boots from the stored token and tries it once.
  core::TokenManager tokens(store_.config());
  core::UpstreamScheduler scheduler(tokens);
  UpstreamDispatcher dispatcher(sender_, scheduler, tokens, store_, writer_, clock_);
  const auto poll_restarted = [&](std::uint64_t now_ms) {
    clock_.set(now_ms);
    return capture([&] { dispatcher.poll(true); });
  };
  EXPECT_EQ(poll_restarted(kDayMs), "");
  ASSERT_EQ(sender_.sends, 2);
  EXPECT_NE(sender_.last_body.find(kRefreshToken), std::string::npos);
  EXPECT_EQ(respond(kDayMs, 400, fixture("token_invalid_grant.json")), kExpired);
  EXPECT_TRUE(tokens.auth_expired());

  for (const std::uint64_t now_ms : {kDayMs + 10, 2 * kDayMs}) {
    EXPECT_EQ(poll_restarted(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(writer_.calls, 0);
}

TEST_F(UpstreamDispatcherTest, RateLimitWaitsRetryAfterAndLeavesTheBackoff) {
  grant(0);
  ASSERT_EQ(poll(kRenewAfterMs), "");
  EXPECT_EQ(respond(kRenewAfterMs, 429, "", "Retry-After: 120\r\n"), rate_limited(120));
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));
  EXPECT_EQ(poll(kRenewAfterMs + 119999), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(kRenewAfterMs + 120000), "");
  EXPECT_EQ(sender_.sends, 3);

  // The Backoff was left alone: the next failure is its first, which waits
  // exactly 1 s.
  ASSERT_EQ(fail(kRenewAfterMs + 120000, Failure::kTimeout), failed("timeout"));
  EXPECT_EQ(poll(kRenewAfterMs + 120999), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(poll(kRenewAfterMs + 121000), "");
  EXPECT_EQ(sender_.sends, 4);
}

TEST_F(UpstreamDispatcherTest, RetryAfterIsClampedToOneSecondToOneDay) {
  ASSERT_EQ(poll(0), "");
  EXPECT_EQ(respond(0, 429, "", "Retry-After: 0\r\n"), rate_limited(1));
  EXPECT_EQ(poll(999), "");
  EXPECT_EQ(sender_.sends, 1);
  EXPECT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.sends, 2);

  EXPECT_EQ(respond(1000, 429, "", "Retry-After: 999999999\r\n"), rate_limited(86400));
  EXPECT_EQ(poll(1000 + kDayMs - 1), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(1000 + kDayMs), "");
  EXPECT_EQ(sender_.sends, 3);
}

TEST_F(UpstreamDispatcherTest, TransportFailuresBackOff) {
  ASSERT_EQ(poll(0), "");
  EXPECT_EQ(fail(0, Failure::kTimeout), failed("timeout"));
  EXPECT_EQ(poll(999), "");
  EXPECT_EQ(sender_.sends, 1);
  EXPECT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.sends, 2);

  EXPECT_EQ(fail(1000, Failure::kConnectionLost), failed("connection"));
  // A second consecutive failure waits 1 to 2 s.
  EXPECT_EQ(poll(1999), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(3000), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_FALSE(tokens_.authorized(3000));
}

TEST_F(UpstreamDispatcherTest, ConnectionThatCannotOpenIsAFailedAttempt) {
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(0), failed("connection"));
  EXPECT_EQ(sender_.sends, 1);
  EXPECT_FALSE(sender_.awaiting_callback());
  EXPECT_TRUE(all_zero(sender_.last_body_view)) << "the body outlived send()";
  EXPECT_EQ(poll(999), "");
  EXPECT_EQ(sender_.sends, 1);

  sender_.result = SendResult::kAccepted;
  EXPECT_EQ(poll(1000), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_TRUE(sender_.awaiting_callback());
}

TEST_F(UpstreamDispatcherTest, RefusedSendIsSilentAndRetriedWithoutBackoff) {
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(0), "");
  EXPECT_EQ(poll(10), "");
  sender_.result = SendResult::kNotTrusted;
  EXPECT_EQ(poll(20), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_FALSE(sender_.awaiting_callback());
  EXPECT_TRUE(all_zero(sender_.last_body_view)) << "the body outlived send()";

  // The refusals left the Backoff alone: the first real failure waits
  // exactly 1 s.
  sender_.result = SendResult::kAccepted;
  ASSERT_EQ(poll(30), "");
  ASSERT_EQ(fail(30, Failure::kTimeout), failed("timeout"));
  EXPECT_EQ(poll(1029), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(1030), "");
  EXPECT_EQ(sender_.sends, 5);
}

TEST_F(UpstreamDispatcherTest, SuccessResetsTheBackoff) {
  ASSERT_EQ(poll(0), "");
  ASSERT_EQ(fail(0, Failure::kTimeout), failed("timeout"));  // Waits 1 s.
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(fail(1000, Failure::kTimeout), failed("timeout"));  // Waits 1 to 2 s.
  ASSERT_EQ(poll(3000), "");
  ASSERT_EQ(fail(3000, Failure::kConnectionLost), failed("connection"));  // Waits 2 to 4 s.
  ASSERT_EQ(poll(7000), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(respond(7000, 200, fixture("token_granted.json")), kRenewed);

  ASSERT_EQ(poll(7000 + kRenewAfterMs), "");
  ASSERT_EQ(respond(7000 + kRenewAfterMs, 503, ""), failed("http_503"));
  EXPECT_EQ(poll(7000 + kRenewAfterMs + 999), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(poll(7000 + kRenewAfterMs + 1000), "");
  EXPECT_EQ(sender_.sends, 6);
}

TEST_F(UpstreamDispatcherTest, ApiUnauthorizedGetsOneRenewalBeforeItsReplay) {
  grant(0);
  // An API request (story 1.6 onwards) gets a 401 on its first attempt.
  ASSERT_EQ(scheduler_.next(1000, true), Next::kRequest);
  scheduler_.request_sent();
  ASSERT_EQ(scheduler_.request_answered(401), core::UpstreamScheduler::Answer::kAwaitRefresh);

  // The renewal goes out at once, well before its usual time.
  EXPECT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(1010), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(respond(1010, 200, fixture("token_granted_rotated.json")), kRenewed);
  EXPECT_EQ(scheduler_.next(1020, true), Next::kReplay);
  EXPECT_EQ(poll(1020), kSaved);
  EXPECT_EQ(sender_.sends, 2);
}

// A reply that ends the renewal as a failure.
struct FailedReply {
  const char* label;
  int status;
  const char* headers;
  const char* fixture;  // Or nullptr, for `body`.
  const char* body;
  const char* reason;
};

void PrintTo(const FailedReply& reply, std::ostream* out) { *out << reply.label; }

class UpstreamDispatcherFailedReplyTest : public UpstreamDispatcherTest,
                                          public ::testing::WithParamInterface<FailedReply> {};

TEST_P(UpstreamDispatcherFailedReplyTest, BacksOffAndKeepsBothTokens) {
  const FailedReply& reply = GetParam();
  grant(0);
  ASSERT_EQ(poll(kRenewAfterMs), "");
  const std::string body = reply.fixture != nullptr ? fixture(reply.fixture) : reply.body;
  EXPECT_EQ(respond(kRenewAfterMs, reply.status, body, reply.headers), failed(reply.reason));
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));
  EXPECT_TRUE(tokens_.refresh_token().matches(kRefreshToken));
  EXPECT_TRUE(tokens_.authorized(kRenewAfterMs + 1000));
  EXPECT_FALSE(tokens_.auth_expired());

  // A first failure waits exactly 1 s.
  EXPECT_EQ(poll(kRenewAfterMs + 999), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(kRenewAfterMs + 1000), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(writer_.calls, 0);
}

INSTANTIATE_TEST_SUITE_P(
    Replies, UpstreamDispatcherFailedReplyTest,
    ::testing::Values(
        FailedReply{"ServerError", 503, "", nullptr, "", "http_503"},
        FailedReply{"InvalidClient", 400, "", "token_invalid_client.json", nullptr, "http_400"},
        FailedReply{"RateLimitWithoutRetryAfter", 429, "", nullptr, "", "http_429"},
        FailedReply{"RateLimitWithDateRetryAfter", 429,
                    "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n", nullptr, "", "http_429"},
        FailedReply{"GrantWithoutFields", 200, "", "token_invalid_grant.json", nullptr,
                    "unusable_reply"},
        FailedReply{"GrantNotBearer", 200, "", nullptr,
                    R"({"access_token":"fake-access-token-marker-2","token_type":"MAC",)"
                    R"("expires_in":3600})",
                    "unusable_reply"},
        FailedReply{"GrantWithBadTokenCharacters", 200, "", nullptr,
                    R"({"access_token":"fake access","token_type":"Bearer","expires_in":3600,)"
                    R"("refresh_token":"fake-refresh-token-marker-3"})",
                    "unusable_reply"},
        FailedReply{"GrantTooShort", 200, "", nullptr,
                    R"({"access_token":"fake-access-token-marker-2","token_type":"Bearer",)"
                    R"("expires_in":59})",
                    "unusable_reply"},
        FailedReply{"GrantNotAnInteger", 200, "", nullptr,
                    R"({"access_token":"fake-access-token-marker-2","token_type":"Bearer",)"
                    R"("expires_in":3600.5})",
                    "unusable_reply"},
        FailedReply{"NotJson", 200, "", nullptr, "<html>busy</html>", "unusable_reply"}),
    [](const ::testing::TestParamInfo<FailedReply>& info) { return std::string(info.param.label); });

}  // namespace
}  // namespace picoloco::adapters::spotify
