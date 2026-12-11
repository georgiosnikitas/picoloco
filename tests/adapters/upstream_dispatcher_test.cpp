// The dispatcher against a fake sender and writer: the renewals, device and
// playback polls and commands it sends, when it saves, how it finishes each
// request, and exactly what it logs, through a log that echoes to stdout as
// a Debug build's does. The tokens and the client ID are marker values, and
// every test checks that stdout holds only the fixed lines and never a
// marker, the Authorization header or any part of a reply body.

#include "adapters/spotify/upstream_dispatcher.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <ostream>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "adapters/platform/usb_log.hpp"
#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "core/playback_model.hpp"
#include "core/poller.hpp"
#include "core/provisioned_config.hpp"
#include "core/status.hpp"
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
using SendResult = UpstreamSender::SendResult;

constexpr std::string_view kClientId = "client-id-marker-0";
constexpr std::string_view kRefreshToken = "refresh-token-marker-0";
// The tokens in token_granted.json and token_granted_rotated.json.
constexpr std::string_view kGrantedAccessToken = "fake-access-token-marker-1";
constexpr std::string_view kRotatedAccessToken = "fake-access-token-marker-2";
constexpr std::string_view kRotatedRefreshToken = "fake-refresh-token-marker-3";
constexpr std::string_view kMarkers[] = {kClientId, kRefreshToken, kGrantedAccessToken,
                                         kRotatedAccessToken, kRotatedRefreshToken};
// Text that appears only in requests and reply bodies.
constexpr std::string_view kBodyFragments[] = {
    "{", "\"", "<", "Bearer", "Authorization", "scope", "invalid", "Invalid", "revoked",
    "error", "Placeholder", "is_playing", "scdn", "0000000000", "device_ids", "is_restricted",
    "Content-Type"};

// A grant of 3600 s is renewed 300 s early.
constexpr std::uint64_t kRenewAfterMs = 3300 * 1000;
constexpr std::uint64_t kDayMs = 24ULL * 3600 * 1000;

constexpr std::string_view kRenewed = "picoloco: spotify token renewed\n";
constexpr std::string_view kExpired =
    "picoloco: spotify authorization expired; reprovision the Pico\n";
constexpr std::string_view kSaved = "picoloco: refresh token saved\n";
constexpr std::string_view kSaveFailed = "picoloco: refresh token save failed\n";
constexpr std::string_view kPlayerTarget = "/v1/me/player?market=from_token&additional_types=track";
constexpr std::string_view kDevicesTarget = "/v1/me/player/devices";
// A device poll's reply that lists nothing, so the device list is only the
// playback poll's device.
constexpr std::string_view kNoDevices = R"({"devices":[]})";

std::string failed(std::string_view reason) {
  return "picoloco: spotify token renewal failed reason=" + std::string(reason) + "\n";
}

std::string rate_limited(std::uint32_t retry_after_s) {
  return "picoloco: spotify token renewal rate limited retry_after_s=" +
         std::to_string(retry_after_s) + "\n";
}

std::string poll_failed(std::string_view reason) {
  return "picoloco: spotify playback poll failed reason=" + std::string(reason) + "\n";
}

std::string poll_rate_limited(std::uint32_t retry_after_s) {
  return "picoloco: spotify playback poll rate limited retry_after_s=" +
         std::to_string(retry_after_s) + "\n";
}

std::string devices_failed(std::string_view reason) {
  return "picoloco: spotify device poll failed reason=" + std::string(reason) + "\n";
}

std::string devices_rate_limited(std::uint32_t retry_after_s) {
  return "picoloco: spotify device poll rate limited retry_after_s=" +
         std::to_string(retry_after_s) + "\n";
}

std::string command_failed(core::CommandKind kind, std::string_view reason) {
  return "picoloco: spotify " + std::string(core::to_string(kind)) +
         " command failed reason=" + std::string(reason) + "\n";
}

// The only lines renewals, polls and commands print (Design Notes); a
// successful poll or command prints nothing.
bool is_fixed_line(const std::string& line) {
  static const std::regex kFixedLines(
      "picoloco: (spotify token renewed"
      "|spotify token renewal failed reason=(timeout|connection|http_[0-9]+|unusable_reply)"
      "|spotify token renewal rate limited retry_after_s=[0-9]+"
      "|spotify authorization expired; reprovision the Pico"
      "|refresh token saved"
      "|refresh token save failed"
      "|spotify playback poll failed reason=(timeout|connection|http_[0-9]+|unusable_reply)"
      "|spotify playback poll rate limited retry_after_s=[0-9]+"
      "|spotify device poll failed reason=(timeout|connection|http_[0-9]+|unusable_reply)"
      "|spotify device poll rate limited retry_after_s=[0-9]+"
      "|spotify (play|pause|next|prev|volume|device) command failed reason="
      "(http_[0-9]+|timeout|connection|expired|rate_limited|no_active_device|restricted_device"
      "|device_gone|volume_unsupported|auth_expired|renewal_failed))");
  return std::regex_match(line, kFixedLines);
}

// The level Design Notes give each fixed line the dispatcher logs.
core::LogLevel level_of(std::string_view message) {
  if (message == "spotify authorization expired; reprovision the Pico" ||
      message == "refresh token save failed") {
    return core::LogLevel::kError;
  }
  if (message == "spotify token renewed" || message == "refresh token saved") {
    return core::LogLevel::kInfo;
  }
  return core::LogLevel::kWarn;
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
    // The RAM log keeps the same lines, each at its level.
    ring_.for_each([](std::uint64_t, core::LogLevel level, std::string_view message) {
      EXPECT_TRUE(is_fixed_line("picoloco: " + std::string(message))) << message;
      EXPECT_EQ(core::to_string(level), core::to_string(level_of(message))) << message;
    });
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

  // Sends the device poll due at `now_ms`, which goes before a due playback
  // poll, and answers it with `body` at `now_ms`.
  void answer_device_poll(std::uint64_t now_ms, std::string_view body = kNoDevices) {
    const int sends = sender_.sends;
    ASSERT_EQ(poll(now_ms), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    ASSERT_EQ(sender_.last_target, kDevicesTarget);
    ASSERT_TRUE(poller_.devices_in_flight());
    ASSERT_EQ(respond(now_ms, 200, body), "") << "a successful device poll prints nothing";
  }

  // Grants a token at 0, then reads the state at `now_ms`, answers the device
  // poll that goes first with `devices`, and sends the first playback poll.
  void send_first_poll(std::uint64_t now_ms, std::string_view devices = kNoDevices) {
    grant(0);
    poller_.state_read(now_ms);
    answer_device_poll(now_ms, devices);
    ASSERT_EQ(poll(now_ms), "");
    ASSERT_EQ(sender_.sends, 3);
    ASSERT_EQ(sender_.last_target, kPlayerTarget);
    ASSERT_TRUE(poller_.in_flight());
  }

  tests::FakeClock clock_;
  core::LogRing ring_;
  platform::UsbLog log_{ring_, clock_, true};
  tests::FakeConfigStore store_;
  tests::FakeConfigWriter writer_;
  tests::FakeUpstreamSender sender_;
  core::TokenManager tokens_{complete_config()};
  core::UpstreamScheduler scheduler_{tokens_};
  core::PlaybackModel model_;
  core::Poller poller_{model_, core::Status::kStarting};
  core::CommandQueue commands_;
  UpstreamDispatcher dispatcher_{sender_, scheduler_, tokens_, poller_, commands_,
                                 store_,  writer_,    clock_,  log_};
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
  // Before the first time sync nothing has failed, so the status stays
  // starting however long that takes (AD-7).
  EXPECT_EQ(model_.status(), core::Status::kStarting);
  EXPECT_EQ(model_.seq(), 0U);
  EXPECT_EQ(poll(kDayMs + 10), "");
  EXPECT_EQ(sender_.sends, 1);
}

TEST_F(UpstreamDispatcherTest, SendsNothingWithAnIncompleteConfig) {
  core::ProvisionedConfig incomplete = complete_config();
  ASSERT_TRUE(incomplete.client_id.assign(""));
  store_.set_config(incomplete);
  core::TokenManager tokens(incomplete);
  core::UpstreamScheduler scheduler(tokens);
  UpstreamDispatcher dispatcher(sender_, scheduler, tokens, poller_, commands_, store_, writer_,
                                clock_, log_);
  for (const std::uint64_t now_ms : {std::uint64_t{0}, std::uint64_t{1000}, kDayMs}) {
    clock_.set(now_ms);
    poller_.state_read(now_ms);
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
  EXPECT_EQ(model_.status(), core::Status::kAuthExpired);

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
  core::PlaybackModel model;
  core::Poller poller(model, core::Status::kStarting);
  core::CommandQueue commands;
  UpstreamDispatcher dispatcher(sender_, scheduler, tokens, poller, commands, store_, writer_,
                                clock_, log_);
  const auto poll_restarted = [&](std::uint64_t now_ms) {
    clock_.set(now_ms);
    return capture([&] { dispatcher.poll(true); });
  };
  EXPECT_EQ(poll_restarted(kDayMs), "");
  ASSERT_EQ(sender_.sends, 2);
  EXPECT_NE(sender_.last_body.find(kRefreshToken), std::string::npos);
  EXPECT_EQ(respond(kDayMs, 400, fixture("token_invalid_grant.json")), kExpired);
  EXPECT_TRUE(tokens.auth_expired());
  EXPECT_EQ(model.status(), core::Status::kAuthExpired);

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
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(kRenewAfterMs), 120U);
  // The wait holds every request: the access token is still valid, but no
  // poll goes either.
  poller_.state_read(kRenewAfterMs + 50000);
  EXPECT_EQ(poll(kRenewAfterMs + 50000), "");
  EXPECT_EQ(poll(kRenewAfterMs + 119999), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(kRenewAfterMs + 120000), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_host, Host::kAccounts) << "the renewal goes first";
  EXPECT_EQ(model_.status(), core::Status::kStarting);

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
  const std::uint32_t seq = model_.seq();
  EXPECT_EQ(poll(0), failed("connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline) << "no internet path";
  EXPECT_EQ(model_.seq(), seq + 1);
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

// A poll is due only after a read, waits for its token, and carries it in
// the Authorization header to api.spotify.com with no body.
TEST_F(UpstreamDispatcherTest, PollWaitsForAReadThenGetsPlaybackWithTheBearerHeader) {
  grant(0);
  EXPECT_EQ(poll(10), "");
  EXPECT_EQ(poll(60000), "");
  EXPECT_EQ(sender_.sends, 1);

  poller_.state_read(61000);
  answer_device_poll(61000);
  EXPECT_EQ(poll(61000), "");
  ASSERT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_host, Host::kApi);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_EQ(sender_.last_headers, "Authorization: Bearer fake-access-token-marker-1\r\n");
  EXPECT_EQ(sender_.last_body, "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_TRUE(poller_.in_flight());

  // Never a second poll while one is in flight.
  poller_.state_read(70000);
  EXPECT_EQ(poll(70000), "");
  EXPECT_EQ(sender_.sends, 3);
}

TEST_F(UpstreamDispatcherTest, NoPollIsSentBeforeTheFirstRenewal) {
  poller_.state_read(0);
  ASSERT_EQ(poll(0), "");
  ASSERT_EQ(sender_.sends, 1);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  ASSERT_EQ(respond(10, 200, fixture("token_granted.json")), kRenewed);
  answer_device_poll(20);
  EXPECT_EQ(poll(20), "");
  ASSERT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherTest, PlaybackReplyUpdatesTheModelSilently) {
  send_first_poll(1000);
  EXPECT_EQ(respond(1500, 200, fixture("player_playing.json")), "");
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title.view(), "Placeholder Track");
  EXPECT_EQ(model_.active_device_id().view(), "0000000000000000000000000000000000000001");
  EXPECT_EQ(model_.last_success_ms(), 1500U);

  // The next poll goes 2.5 s after this one settled.
  poller_.state_read(3999);
  EXPECT_EQ(poll(3999), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(poll(4000), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(respond(4000, 204, ""), "");
  EXPECT_EQ(model_.status(), core::Status::kIdle);
  EXPECT_FALSE(model_.track());
}

TEST_F(UpstreamDispatcherTest, DueRenewalGoesBeforeAPoll) {
  grant(0);
  poller_.state_read(kRenewAfterMs);
  EXPECT_EQ(poll(kRenewAfterMs), "");
  ASSERT_EQ(sender_.sends, 2);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(poll(kRenewAfterMs + 10), "");
  EXPECT_EQ(sender_.sends, 2);
  ASSERT_EQ(respond(kRenewAfterMs + 20, 200, fixture("token_granted.json")), kRenewed);
  answer_device_poll(kRenewAfterMs + 30);
  EXPECT_EQ(poll(kRenewAfterMs + 30), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherTest, RenewalWaitsForThePollInFlight) {
  send_first_poll(kRenewAfterMs - 10);
  EXPECT_EQ(poll(kRenewAfterMs), "");
  EXPECT_EQ(sender_.sends, 3);
  ASSERT_EQ(respond(kRenewAfterMs + 10, 200, fixture("player_paused.json")), "");
  EXPECT_EQ(model_.status(), core::Status::kPaused);
  EXPECT_EQ(poll(kRenewAfterMs + 20), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
}

TEST_F(UpstreamDispatcherTest, PollThatCannotConnectFailsAtOnce) {
  grant(0);
  poller_.state_read(1000);
  answer_device_poll(1000);
  sender_.result = SendResult::kNoConnection;
  const std::uint32_t seq = model_.seq();
  EXPECT_EQ(poll(1000), poll_failed("connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline) << "no internet path";
  EXPECT_EQ(model_.seq(), seq + 1);
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_FALSE(sender_.awaiting_callback());
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());

  // A first failure waits 2.5 s.
  sender_.result = SendResult::kAccepted;
  poller_.state_read(3499);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(poll(3500), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_TRUE(poller_.in_flight());
}

TEST_F(UpstreamDispatcherTest, RefusedPollIsSilentAndStaysDue) {
  grant(0);
  poller_.state_read(1000);
  answer_device_poll(1000);
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(1000), "");
  EXPECT_EQ(poll(1010), "");
  sender_.result = SendResult::kNotTrusted;
  EXPECT_EQ(poll(1020), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(poller_.in_flight());

  sender_.result = SendResult::kAccepted;
  EXPECT_EQ(poll(1030), "");
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_TRUE(poller_.in_flight());
}

TEST_F(UpstreamDispatcherTest, RateLimitedPollWaitsItsRetryAfter) {
  send_first_poll(1000);
  EXPECT_EQ(respond(1000, 429, "", "Retry-After: 30\r\n"), poll_rate_limited(30));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  poller_.state_read(30999);
  EXPECT_EQ(poll(30999), "");
  EXPECT_EQ(sender_.sends, 3);
  // The device poll, due since 11 s, waited for the Retry-After too.
  answer_device_poll(31000);
  EXPECT_EQ(poll(31000), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);

  // A wait under 2.5 s still waits 2.5 s, and 0 counts as 1 s.
  EXPECT_EQ(respond(31000, 429, "", "Retry-After: 0\r\n"), poll_rate_limited(1));
  EXPECT_EQ(poll(33499), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(poll(33500), "");
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_EQ(model_.status(), core::Status::kStarting);
}

TEST_F(UpstreamDispatcherTest, PollGetsOneRenewalAndOneReplayAfterA401) {
  send_first_poll(1000);
  EXPECT_EQ(respond(1000, 401, ""), "");
  EXPECT_TRUE(poller_.in_flight()) << "the same poll is still in flight";
  EXPECT_TRUE(tokens_.access_token().empty());

  // The renewal goes out at once, well before its usual time.
  EXPECT_EQ(poll(1010), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(1020, 200, fixture("token_granted_rotated.json")), kRenewed);

  // The same poll goes out once more, with the new token.
  EXPECT_EQ(poll(1030), kSaved);
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kApi);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_EQ(sender_.last_headers, "Authorization: Bearer fake-access-token-marker-2\r\n");
  EXPECT_EQ(sender_.last_body, "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(scheduler_.holding());

  EXPECT_EQ(respond(1040, 200, fixture("player_playing.json")), "");
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  EXPECT_EQ(model_.seq(), 1U);

  // One poll, settled at 1040: the next one is due 2.5 s later.
  poller_.state_read(3539);
  EXPECT_EQ(poll(3539), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(poll(3540), "");
  EXPECT_EQ(sender_.sends, 6);
}

TEST_F(UpstreamDispatcherTest, A401OnTheReplayFailsThePoll) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(respond(1040, 401, ""), poll_failed("http_401"));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));
  EXPECT_EQ(poll(1050), "");
  EXPECT_EQ(sender_.sends, 5);
}

// A replayed poll stops being held once it goes out, so a renewal that fails
// later has nothing to drop, and the polls due by then go at once.
TEST_F(UpstreamDispatcherTest, AnsweredReplayLeavesNothingForALaterFailedRenewalToDrop) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");  // The renewal: the next is due kRenewAfterMs later.
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.sends, 5);
  ASSERT_EQ(respond(1040, 200, fixture("player_playing.json")), "");

  const std::uint64_t t = 1010 + kRenewAfterMs;
  poller_.state_read(t);
  ASSERT_TRUE(poller_.poll_due(t));
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.sends, 6);
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(t + 10, 503, ""), failed("http_503"));

  // The access token is still valid, so the due polls go next.
  answer_device_poll(t + 20);
  EXPECT_TRUE(poller_.poll_due(t + 20));
  EXPECT_EQ(poll(t + 20), "");
  ASSERT_EQ(sender_.sends, 8);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_TRUE(poller_.in_flight());
}

TEST_F(UpstreamDispatcherTest, HeldPollIsDroppedWhenTheRenewalFails) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  // Only the renewal's line: the dropped poll adds none.
  EXPECT_EQ(respond(1020, 503, ""), failed("http_503"));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), core::Status::kSpotifyUnavailable) << "the renewal's outage";
  EXPECT_EQ(model_.seq(), 1U) << "reported once";

  // Nothing is replayed; the renewal is retried 1 s later.
  EXPECT_EQ(poll(2019), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(2020), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
}

TEST_F(UpstreamDispatcherTest, HeldPollIsDroppedWhenAuthorizationExpires) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  EXPECT_EQ(respond(1020, 400, fixture("token_invalid_grant.json")), kExpired);
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_EQ(model_.status(), core::Status::kAuthExpired);
  for (const std::uint64_t now_ms : {std::uint64_t{1030}, std::uint64_t{60000}, kDayMs}) {
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, 4);
}

class UpstreamDispatcherHeldPollTest : public UpstreamDispatcherTest {
 protected:
  // Sends the first poll at 1000, answers it with a 401 and sends the
  // renewal that holds it at 1010.
  void hold_first_poll() {
    send_first_poll(1000);
    ASSERT_EQ(respond(1000, 401, ""), "");
    ASSERT_TRUE(scheduler_.holding());
    ASSERT_EQ(poll(1010), "");
    ASSERT_EQ(sender_.sends, 4);
    ASSERT_EQ(sender_.last_host, Host::kAccounts);
  }

  // The held poll was dropped at `failed_at_ms` along with its renewal: no
  // replay goes out, the renewal is retried after its 1 s Backoff, and once
  // granted, polling resumes 2.5 s after the dropped poll settled.
  void expect_polling_resumes(std::uint64_t failed_at_ms) {
    EXPECT_FALSE(poller_.in_flight());
    EXPECT_FALSE(scheduler_.holding());
    const int sends = sender_.sends;
    EXPECT_EQ(poll(failed_at_ms + 999), "");
    EXPECT_EQ(sender_.sends, sends);
    EXPECT_EQ(poll(failed_at_ms + 1000), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    EXPECT_EQ(sender_.last_host, Host::kAccounts);
    ASSERT_EQ(respond(failed_at_ms + 1010, 200, fixture("token_granted.json")), kRenewed);
    poller_.state_read(failed_at_ms + 2499);
    EXPECT_EQ(poll(failed_at_ms + 2499), "");
    EXPECT_EQ(sender_.sends, sends + 1);
    EXPECT_EQ(poll(failed_at_ms + 2500), "");
    ASSERT_EQ(sender_.sends, sends + 2);
    EXPECT_EQ(sender_.last_target, kPlayerTarget);
    EXPECT_TRUE(poller_.in_flight());
  }
};

TEST_F(UpstreamDispatcherHeldPollTest, IsDroppedWhenTheRenewalTimesOut) {
  hold_first_poll();
  // Only the renewal's line: the dropped poll adds none.
  EXPECT_EQ(fail(1020, Failure::kTimeout), failed("timeout"));
  expect_polling_resumes(1020);
}

TEST_F(UpstreamDispatcherHeldPollTest, IsDroppedWhenTheRenewalLosesItsConnection) {
  hold_first_poll();
  EXPECT_EQ(fail(1020, Failure::kConnectionLost), failed("connection"));
  expect_polling_resumes(1020);
}

TEST_F(UpstreamDispatcherHeldPollTest, IsDroppedWhenTheRenewalCannotConnect) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 401, ""), "");
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(1010), failed("connection"));
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_FALSE(sender_.awaiting_callback());
  sender_.result = SendResult::kAccepted;
  expect_polling_resumes(1010);
}

TEST_F(UpstreamDispatcherHeldPollTest, IsDroppedWhenTheRenewalIsRateLimited) {
  hold_first_poll();
  EXPECT_EQ(respond(1020, 429, "", "Retry-After: 30\r\n"), rate_limited(30));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());
  // Neither a replay nor a renewal goes out before the Retry-After passes.
  for (const std::uint64_t now_ms : {std::uint64_t{1030}, std::uint64_t{3520}, std::uint64_t{31019}}) {
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(31020), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
}

TEST_F(UpstreamDispatcherHeldPollTest, ReplayThatCannotConnectFailsThePollOnce) {
  hold_first_poll();
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(1030), poll_failed("connection"));
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());

  // Nothing more on the following loop passes until the poll's 2.5 s wait.
  sender_.result = SendResult::kAccepted;
  for (std::uint64_t now_ms = 1040; now_ms <= 1130; now_ms += 10) {
    EXPECT_EQ(poll(now_ms), "");
  }
  EXPECT_EQ(poll(3529), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(poll(3530), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// A replay that cannot connect stops being held as well, so a renewal that
// fails later has nothing to drop, and the polls due by then go at once.
TEST_F(UpstreamDispatcherHeldPollTest, ReplayThatCannotConnectLeavesNothingForALaterFailedRenewalToDrop) {
  hold_first_poll();
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  sender_.result = SendResult::kNoConnection;
  ASSERT_EQ(poll(1030), poll_failed("connection"));
  ASSERT_EQ(sender_.sends, 5);
  sender_.result = SendResult::kAccepted;

  // The renewal sent at 1010 is due again kRenewAfterMs later, and fails.
  const std::uint64_t t = 1010 + kRenewAfterMs;
  poller_.state_read(t);
  ASSERT_TRUE(poller_.poll_due(t));
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.sends, 6);
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(t + 10, 503, ""), failed("http_503"));

  // The access token is still valid, so the due polls go next.
  answer_device_poll(t + 20);
  EXPECT_TRUE(poller_.poll_due(t + 20));
  EXPECT_EQ(poll(t + 20), "");
  ASSERT_EQ(sender_.sends, 8);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_TRUE(poller_.in_flight());
}

TEST_F(UpstreamDispatcherHeldPollTest, ReplayThatTimesOutFailsThePoll) {
  hold_first_poll();
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(fail(1040, Failure::kTimeout), poll_failed("timeout"));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(poll(3539), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(poll(3540), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// Story 1.5's held-401 hand-off: a 401 that arrives while a renewal Backoff
// wait is pending holds the poll, still in flight, until the wait ends; then
// one renewal and one replay of the same poll go out.
TEST_F(UpstreamDispatcherTest, A401DuringARenewalWaitHoldsThePollUntilTheWaitEnds) {
  const std::uint64_t t = kRenewAfterMs;
  grant(0);
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.sends, 2);
  ASSERT_EQ(respond(t + 10, 503, ""), failed("http_503"));  // Retried at t + 1010.

  // The access token is still valid, so it carries the polls meanwhile.
  poller_.state_read(t + 20);
  answer_device_poll(t + 20);
  ASSERT_EQ(poll(t + 20), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(t + 30, 401, ""), "");
  EXPECT_TRUE(scheduler_.holding());

  for (const std::uint64_t now_ms : {t + 40, t + 500, t + 1009}) {
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_TRUE(poller_.in_flight());

  EXPECT_EQ(poll(t + 1010), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(t + 1020, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_EQ(poll(t + 1030), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_host, Host::kApi);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_FALSE(scheduler_.holding());

  EXPECT_EQ(respond(t + 1040, 200, fixture("player_playing.json")), "");
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  EXPECT_EQ(sender_.sends, 6);
}

// A poll reply or failure that settles the poll as failed, and the outage
// it shows.
struct PollFailure {
  const char* label;
  int status;  // 0: no response, `failure` instead.
  Failure failure;
  const char* headers;
  const char* body;
  const char* reason;
  core::Status outage;
};

void PrintTo(const PollFailure& failure, std::ostream* out) { *out << failure.label; }

class UpstreamDispatcherPollFailureTest : public UpstreamDispatcherTest,
                                          public ::testing::WithParamInterface<PollFailure> {};

TEST_P(UpstreamDispatcherPollFailureTest, ShowsItsOutageKeepsThePlaybackAndWaits) {
  const PollFailure& failure = GetParam();
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 200, fixture("player_playing.json")), "");
  const std::uint32_t seq = model_.seq();

  ASSERT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 4);
  const std::string printed = failure.status == 0
                                  ? fail(3500, failure.failure)
                                  : respond(3500, failure.status, failure.body, failure.headers);
  EXPECT_EQ(printed, poll_failed(failure.reason));
  EXPECT_FALSE(poller_.in_flight());
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), failure.outage);
  EXPECT_EQ(model_.seq(), seq + 1) << "only the status changed";
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title.view(), "Placeholder Track");
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));

  // A first failure waits 2.5 s.
  poller_.state_read(5999);
  EXPECT_EQ(poll(5999), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(6000), "");
  EXPECT_EQ(sender_.sends, 5);
}

constexpr core::Status kOffline = core::Status::kOffline;
constexpr core::Status kUnavailable = core::Status::kSpotifyUnavailable;

INSTANTIATE_TEST_SUITE_P(
    Failures, UpstreamDispatcherPollFailureTest,
    ::testing::Values(
        PollFailure{"Timeout", 0, Failure::kTimeout, "", "", "timeout", kUnavailable},
        PollFailure{"ConnectionLost", 0, Failure::kConnectionLost, "", "", "connection", kOffline},
        PollFailure{"ServerError", 503, Failure::kTimeout, "", "", "http_503", kUnavailable},
        PollFailure{"BadGateway", 502, Failure::kTimeout, "", "<html>bad gateway</html>",
                    "http_502", kUnavailable},
        PollFailure{"Forbidden", 403, Failure::kTimeout, "",
                    R"({"error":{"status":403,"message":"Player command failed"}})", "http_403",
                    kUnavailable},
        PollFailure{"NotFound", 404, Failure::kTimeout, "", "", "http_404", kUnavailable},
        PollFailure{"NotJson", 200, Failure::kTimeout, "", "<html>busy</html>", "unusable_reply",
                    kUnavailable},
        PollFailure{"NotAnObject", 200, Failure::kTimeout, "", "[]", "unusable_reply",
                    kUnavailable},
        PollFailure{"PlayingNotABoolean", 200, Failure::kTimeout, "",
                    R"({"is_playing":"yes","item":null})", "unusable_reply", kUnavailable}),
    [](const ::testing::TestParamInfo<PollFailure>& info) { return std::string(info.param.label); });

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
  EXPECT_EQ(model_.status(), core::Status::kSpotifyUnavailable);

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

// --- Commands ------------------------------------------------------------------

using Command = core::CommandQueue::Command;
using core::ApiError;
using core::CommandKind;
using core::CommandState;

constexpr std::string_view kNextTarget = "/v1/me/player/next";
constexpr std::string_view kPauseTarget = "/v1/me/player/pause";
constexpr std::string_view kPrevTarget = "/v1/me/player/previous";
// A track playing on an active device that Spotify won't let anyone control.
constexpr std::string_view kRestrictedReply =
    R"({"is_playing":true,"progress_ms":1000,"item":null,"device":{"id":"device-2",)"
    R"("is_active":true,"is_restricted":true,"name":"Kitchen","type":"Speaker",)"
    R"("supports_volume":false,"volume_percent":null}})";

class UpstreamDispatcherCommandTest : public UpstreamDispatcherTest {
 protected:
  // Grants a token at 0 and settles both polls at `now_ms`: the device poll
  // lists `devices`, and the playback poll shows a track playing on an active
  // device that is not restricted. The next playback poll is due 2.5 s
  // later, and the next device poll 10 s later.
  void start_playing(std::uint64_t now_ms, std::string_view devices = kNoDevices) {
    send_first_poll(now_ms, devices);
    ASSERT_EQ(respond(now_ms, 200, fixture("player_playing.json")), "");
    ASSERT_EQ(model_.status(), core::Status::kPlaying);
    ASSERT_NE(core::active_device(model_), nullptr);
  }

  std::uint32_t enqueue(CommandKind kind, std::uint64_t now_ms) {
    return commands_.enqueue(kind, now_ms).id;
  }

  const Command& latest(core::CommandClass command_class = core::CommandClass::kTransport) {
    const Command* command = commands_.latest(command_class);
    EXPECT_NE(command, nullptr) << core::to_string(command_class);
    static const Command kNone{};
    return command != nullptr ? *command : kNone;
  }

  // The last request was `method` `target` to api.spotify.com with only the
  // bearer header for `token`: no body, no device_id, and no header left
  // behind once send() returned.
  void expect_sent(std::string_view method, std::string_view target,
                   std::string_view token = kGrantedAccessToken) {
    EXPECT_EQ(sender_.last_host, Host::kApi);
    EXPECT_EQ(sender_.last_method, method);
    EXPECT_EQ(sender_.last_target, target);
    EXPECT_EQ(sender_.last_headers, "Authorization: Bearer " + std::string(token) + "\r\n");
    EXPECT_EQ(sender_.last_body, "");
    EXPECT_EQ(sender_.last_target.find("device_id"), std::string::npos);
    EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  }

  // While playing from a poll settled at 1000: `kind` is accepted at 1100,
  // sent at 1100, answered 401 at 1110, and its renewal is sent at 1120.
  void hold_command(CommandKind kind) {
    start_playing(1000);
    enqueue(kind, 1100);
    ASSERT_EQ(poll(1100), "");
    ASSERT_EQ(sender_.sends, 4);
    ASSERT_EQ(respond(1110, 401, ""), "");
    ASSERT_TRUE(scheduler_.holding());
    ASSERT_EQ(latest().state, CommandState::kSent);
    ASSERT_EQ(poll(1120), "");
    ASSERT_EQ(sender_.sends, 5);
    ASSERT_EQ(sender_.last_host, Host::kAccounts);
  }

  // Nothing more is sent for the command: the next request, at `now_ms`, is
  // the playback poll.
  void expect_no_replay(std::uint64_t now_ms) {
    EXPECT_FALSE(scheduler_.holding());
    EXPECT_EQ(commands_.in_flight(), nullptr);
    const int sends = sender_.sends;
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    EXPECT_EQ(sender_.last_target, kPlayerTarget);
  }
};

TEST_F(UpstreamDispatcherCommandTest, SendsEachTransportKindWithTheBearerHeaderAndNoBody) {
  struct Expected {
    CommandKind kind;
    std::string_view method;
    std::string_view target;
  };
  start_playing(1000);
  std::uint64_t now_ms = 1100;
  for (const Expected& expected : {Expected{CommandKind::kPlay, "PUT", "/v1/me/player/play"},
                                   Expected{CommandKind::kPause, "PUT", kPauseTarget},
                                   Expected{CommandKind::kNext, "POST", kNextTarget},
                                   Expected{CommandKind::kPrev, "POST", kPrevTarget}}) {
    SCOPED_TRACE(core::to_string(expected.kind));
    const std::uint32_t id = enqueue(expected.kind, now_ms);
    EXPECT_EQ(latest().state, CommandState::kQueued);
    const int sends = sender_.sends;
    EXPECT_EQ(poll(now_ms + 10), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    expect_sent(expected.method, expected.target);
    EXPECT_EQ(latest().id, id);
    EXPECT_EQ(latest().state, CommandState::kSent);
    EXPECT_EQ(respond(now_ms + 20, 204, ""), "") << "a command that succeeds prints nothing";
    EXPECT_EQ(latest().state, CommandState::kDone);
    EXPECT_EQ(latest().error, std::nullopt);

    now_ms += 100;
  }

  // The repeated command triggers coalesce; their forced refreshes wait for
  // the 2.5 s gap from the first polls.
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 9);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherCommandTest, DoneLeavesTheModelUntilTheBoundedPoll) {
  start_playing(1000);  // The next poll would be due at 3500.
  const std::uint32_t seq = model_.seq();
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(respond(1200, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  EXPECT_EQ(model_.seq(), seq) << "only a poll changes the model";
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title.view(), "Placeholder Track");

  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_TRUE(poller_.in_flight());
  ASSERT_EQ(respond(3600, 200, fixture("player_no_images.json")), "");
  EXPECT_EQ(model_.track()->title.view(), "Placeholder Track Without Art");
}

TEST_F(UpstreamDispatcherCommandTest, LatestQueuedCommandWinsAndTheOtherIsNeverSent) {
  start_playing(1000);
  ASSERT_EQ(enqueue(CommandKind::kNext, 1100), 1U);
  EXPECT_EQ(commands_.enqueue(CommandKind::kPause, 1110).superseded_id, 1U);
  EXPECT_EQ(poll(1120), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_sent("PUT", kPauseTarget);
  ASSERT_EQ(respond(1130, 204, ""), "");
  EXPECT_EQ(latest().id, 2U);
  EXPECT_EQ(latest().state, CommandState::kDone);
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget) << "the superseded next never goes";
}

TEST_F(UpstreamDispatcherCommandTest, CommandInFlightFinishesAndTheNewerOneGoesAfterIt) {
  start_playing(1000);
  ASSERT_EQ(enqueue(CommandKind::kNext, 1100), 1U);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  const core::CommandQueue::Accepted newer = commands_.enqueue(CommandKind::kPause, 1110);
  EXPECT_EQ(newer.superseded_id, 0U) << "a sent command is never cancelled";
  EXPECT_EQ(poll(1120), "");
  EXPECT_EQ(sender_.sends, 4) << "one request at a time";

  ASSERT_EQ(respond(1130, 204, ""), "");
  EXPECT_EQ(latest().id, 2U);
  EXPECT_EQ(latest().state, CommandState::kQueued);
  // The newer command goes before the polls the first one made due.
  EXPECT_EQ(poll(1140), "");
  ASSERT_EQ(sender_.sends, 5);
  expect_sent("PUT", kPauseTarget);
  ASSERT_EQ(respond(1150, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 5);
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 7);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// The order row: a due renewal, then the replay of a held poll, then the
// commands oldest first, then the polls, one at a time.
TEST_F(UpstreamDispatcherCommandTest, RenewalThenReplayThenCommandsOldestFirstThenThePoll) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(respond(3510, 401, ""), "");  // The poll is held.
  commands_.enqueue_volume(30, 3520);
  enqueue(CommandKind::kNext, 3530);

  EXPECT_EQ(poll(3540), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(poll(3545), "");
  EXPECT_EQ(sender_.sends, 5);
  ASSERT_EQ(respond(3550, 200, fixture("token_granted.json")), kRenewed);

  EXPECT_EQ(poll(3560), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_EQ(poll(3565), "");
  EXPECT_EQ(sender_.sends, 6);
  ASSERT_EQ(respond(3570, 200, fixture("player_playing.json")), "");

  // The volume command is older, so it goes first.
  EXPECT_EQ(poll(3580), "");
  ASSERT_EQ(sender_.sends, 7);
  expect_sent("PUT", "/v1/me/player/volume?volume_percent=30");
  EXPECT_EQ(poll(3585), "");
  EXPECT_EQ(sender_.sends, 7);
  ASSERT_EQ(respond(3590, 204, ""), "");
  EXPECT_EQ(latest(core::CommandClass::kVolume).state, CommandState::kDone);

  EXPECT_EQ(poll(3600), "");
  ASSERT_EQ(sender_.sends, 8);
  expect_sent("POST", kNextTarget);
  EXPECT_EQ(poll(3605), "");
  EXPECT_EQ(sender_.sends, 8);
  ASSERT_EQ(respond(3610, 204, ""), "");

  answer_device_poll(3620);
  EXPECT_EQ(poll(3620), "");
  EXPECT_EQ(sender_.sends, 9) << "the playback send gap starts at the replay";
  EXPECT_EQ(poll(6059), "");
  ASSERT_EQ(sender_.sends, 9);
  EXPECT_EQ(poll(6060), "");
  ASSERT_EQ(sender_.sends, 10);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherCommandTest, NoActiveDeviceAtDispatchFailsTheCommandUnsent) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  enqueue(CommandKind::kNext, 3510);
  ASSERT_EQ(respond(3520, 204, ""), "");  // Nothing plays anywhere now.
  ASSERT_EQ(core::active_device(model_), nullptr);
  EXPECT_EQ(poll(3530), command_failed(CommandKind::kNext, "no_active_device"));
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kNoActiveDevice);
}

TEST_F(UpstreamDispatcherCommandTest, RestrictedDeviceAtDispatchFailsTheCommandUnsent) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  enqueue(CommandKind::kPause, 3510);
  ASSERT_EQ(respond(3520, 200, kRestrictedReply), "");
  ASSERT_NE(core::active_device(model_), nullptr);
  ASSERT_TRUE(core::active_device(model_)->restricted);
  EXPECT_EQ(poll(3530), command_failed(CommandKind::kPause, "restricted_device"));
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kRestrictedDevice);
}

TEST_F(UpstreamDispatcherCommandTest, CommandThatCannotConnectFailsUnsent) {
  start_playing(1000);
  enqueue(CommandKind::kPlay, 1100);
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(1100), command_failed(CommandKind::kPlay, "connection"));
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_FALSE(sender_.awaiting_callback());
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kOffline);
  EXPECT_EQ(commands_.in_flight(), nullptr);
  EXPECT_FALSE(scheduler_.holding());
}

TEST_F(UpstreamDispatcherCommandTest, RefusedCommandStaysQueuedUntilItsDeadline) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(1100), "");
  sender_.result = SendResult::kNotTrusted;
  EXPECT_EQ(poll(1200), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(latest().state, CommandState::kQueued);

  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(6099), "");
  EXPECT_EQ(latest().state, CommandState::kQueued);
  EXPECT_EQ(poll(6100), command_failed(CommandKind::kNext, "expired"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kUpstreamTimeout);
  // Once it expired, only the due poll was tried.
  EXPECT_EQ(sender_.sends, 7);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherCommandTest, QueuedCommandExpiresEvenWhileUpstreamIsNotReady) {
  start_playing(1000);
  enqueue(CommandKind::kPlay, 2000);
  EXPECT_EQ(poll(6999, false), "");
  EXPECT_EQ(latest().state, CommandState::kQueued);
  EXPECT_EQ(poll(7000, false), command_failed(CommandKind::kPlay, "expired"));
  EXPECT_EQ(latest().error, ApiError::kUpstreamTimeout);
  // Once upstream is ready, only the due poll goes.
  EXPECT_EQ(poll(7010), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherCommandTest, QueuedCommandExpiresBehindABusyUpstream) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  enqueue(CommandKind::kNext, 3600);
  EXPECT_EQ(poll(8599), "");
  EXPECT_EQ(poll(8600), command_failed(CommandKind::kNext, "expired"));
  ASSERT_EQ(respond(8700, 200, fixture("player_playing.json")), "");
  EXPECT_EQ(poll(8710), "");
  EXPECT_EQ(sender_.sends, 4);
}

// An outcome of a command's only attempt, and the status it leaves: an
// outage, or still playing for a refusal that is about the command alone.
struct CommandFailure {
  const char* label;
  int status;  // 0: no response, `failure` instead.
  Failure failure;
  const char* headers;
  const char* body;
  ApiError error;
  const char* reason;
  core::Status after;
};

void PrintTo(const CommandFailure& failure, std::ostream* out) { *out << failure.label; }

// Story 1.7's command table, which transfers and volume commands follow too.
// A 429 starts the shared wait instead (see the rate-limit tests).
const CommandFailure kCommandFailures[] = {
    {"NotFound", 404, Failure::kTimeout, "",
     R"({"error":{"status":404,"message":"No active device found"}})", ApiError::kNoActiveDevice,
     "http_404", core::Status::kPlaying},
    {"Forbidden", 403, Failure::kTimeout, "",
     R"({"error":{"status":403,"message":"Restriction violated"}})", ApiError::kUpstreamRejected,
     "http_403", core::Status::kPlaying},
    {"BadRequest", 400, Failure::kTimeout, "", "", ApiError::kUpstreamRejected, "http_400",
     core::Status::kPlaying},
    {"ServerError", 503, Failure::kTimeout, "", "<html>busy</html>", ApiError::kUpstreamRejected,
     "http_503", core::Status::kSpotifyUnavailable},
    {"InternalError", 500, Failure::kTimeout, "", "", ApiError::kUpstreamRejected, "http_500",
     core::Status::kSpotifyUnavailable},
    {"Redirect", 302, Failure::kTimeout, "", "", ApiError::kUpstreamRejected, "http_302",
     core::Status::kPlaying},
    {"Timeout", 0, Failure::kTimeout, "", "", ApiError::kUpstreamTimeout, "timeout",
     core::Status::kSpotifyUnavailable},
    {"ConnectionLost", 0, Failure::kConnectionLost, "", "", ApiError::kOffline, "connection",
     core::Status::kOffline},
};

// seq goes up when the command's failure changed the status.
std::uint32_t seq_after(const CommandFailure& failure, std::uint32_t seq) {
  return failure.after == core::Status::kPlaying ? seq : seq + 1;
}

constexpr auto failure_name = [](const ::testing::TestParamInfo<CommandFailure>& info) {
  return std::string(info.param.label);
};

class UpstreamDispatcherCommandFailureTest
    : public UpstreamDispatcherCommandTest,
      public ::testing::WithParamInterface<CommandFailure> {};

TEST_P(UpstreamDispatcherCommandFailureTest, FailsTheCommandAndLeavesTheRest) {
  const CommandFailure& failure = GetParam();
  start_playing(1000);
  const std::uint32_t seq = model_.seq();
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  const std::string printed = failure.status == 0
                                  ? fail(1200, failure.failure)
                                  : respond(1200, failure.status, failure.body, failure.headers);
  EXPECT_EQ(printed, command_failed(CommandKind::kNext, failure.reason));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, failure.error);
  EXPECT_EQ(commands_.in_flight(), nullptr);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), failure.after);
  EXPECT_EQ(model_.seq(), seq_after(failure, seq));
  ASSERT_TRUE(model_.track());
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));

  // Polling carries on as before: the next poll is still due at 3500.
  poller_.state_read(3499);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

INSTANTIATE_TEST_SUITE_P(Outcomes, UpstreamDispatcherCommandFailureTest,
                         ::testing::ValuesIn(kCommandFailures), failure_name);

TEST_F(UpstreamDispatcherCommandTest, CommandGetsOneRenewalAndOneReplayAfterA401) {
  hold_command(CommandKind::kPause);
  EXPECT_TRUE(tokens_.access_token().empty());
  EXPECT_FALSE(poller_.in_flight()) << "the poller sees nothing";
  EXPECT_EQ(respond(1130, 200, fixture("token_granted_rotated.json")), kRenewed);

  // The same request goes out once more, with the new token.
  EXPECT_EQ(poll(1140), kSaved);
  ASSERT_EQ(sender_.sends, 6);
  expect_sent("PUT", kPauseTarget, kRotatedAccessToken);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(latest().state, CommandState::kSent);
  EXPECT_EQ(respond(1150, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 8);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherCommandTest, A401OnTheReplayFailsTheCommand) {
  hold_command(CommandKind::kNext);
  ASSERT_EQ(respond(1130, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1140), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(respond(1150, 401, ""), command_failed(CommandKind::kNext, "http_401"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kUpstreamRejected);
  EXPECT_TRUE(tokens_.access_token().matches(kGrantedAccessToken));
  EXPECT_FALSE(scheduler_.holding());
}

TEST_F(UpstreamDispatcherCommandTest, ReplayThatCannotConnectFailsTheCommand) {
  hold_command(CommandKind::kNext);
  ASSERT_EQ(respond(1130, 200, fixture("token_granted.json")), kRenewed);
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(1140), command_failed(CommandKind::kNext, "connection"));
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kOffline);
  sender_.result = SendResult::kAccepted;
  expect_no_replay(3500);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandExpiresAndItsRenewalBringsNoReplay) {
  hold_command(CommandKind::kNext);  // Accepted at 1100; the renewal is in flight.
  EXPECT_EQ(poll(6099), "");
  EXPECT_EQ(latest().state, CommandState::kSent);
  EXPECT_EQ(poll(6100), command_failed(CommandKind::kNext, "expired"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kUpstreamTimeout);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(respond(6110, 200, fixture("token_granted.json")), kRenewed);
  expect_no_replay(6120);
}

// The send deadline is for sending: a command Spotify is still answering
// when it passes is left to finish, whether it was a first send or a replay.
TEST_F(UpstreamDispatcherCommandTest, SentCommandOutlivesItsSendDeadline) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(6100), "");
  EXPECT_EQ(poll(9000), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(latest().state, CommandState::kSent);
  EXPECT_EQ(respond(9100, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  EXPECT_EQ(latest().error, std::nullopt);
}

TEST_F(UpstreamDispatcherCommandTest, ReplayedCommandOutlivesItsSendDeadline) {
  hold_command(CommandKind::kPause);  // Accepted at 1100.
  ASSERT_EQ(respond(1130, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1140), "");
  ASSERT_EQ(sender_.sends, 6);
  ASSERT_EQ(sender_.last_target, kPauseTarget);
  EXPECT_EQ(poll(6100), "");
  EXPECT_EQ(poll(9000), "");
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_EQ(latest().state, CommandState::kSent);
  EXPECT_EQ(respond(9100, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  EXPECT_EQ(latest().error, std::nullopt);
}

// The case for the deadline: a renewal rate limited for 30 s holds every
// request, so a command queued meanwhile would go 30 s late.
TEST_F(UpstreamDispatcherCommandTest, CommandQueuedWhileARenewalWaitsOutARateLimitFailsRateLimited) {
  start_playing(1000);
  const std::uint64_t t = kRenewAfterMs;
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  ASSERT_EQ(respond(t, 429, "", "Retry-After: 30\r\n"), rate_limited(30));
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  enqueue(CommandKind::kNext, t + 10);
  EXPECT_EQ(poll(t + 10), "") << "the access token is still valid, but nothing goes";
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(t + 5009), "");
  EXPECT_EQ(latest().state, CommandState::kQueued);
  EXPECT_EQ(poll(t + 5010), command_failed(CommandKind::kNext, "rate_limited"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_EQ(sender_.sends, 4);

  EXPECT_EQ(poll(t + 29999), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(t + 30000), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  ASSERT_EQ(respond(t + 30010, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_EQ(poll(t + 30020), "");
  EXPECT_EQ(sender_.sends, 5) << "no poll without a reader";
}

// A held command whose deadline passes while a rate-limit wait is pending
// fails RATE_LIMITED too.
TEST_F(UpstreamDispatcherCommandTest, HeldCommandWhoseDeadlinePassesDuringAWaitFailsRateLimited) {
  hold_command(CommandKind::kNext);  // Accepted at 1100; the renewal is in flight.
  ASSERT_EQ(respond(1130, 200, fixture("token_granted.json")), kRenewed);
  // Something else asked Spotify too often meanwhile, before the replay went.
  poller_.rate_limited(30, 1135, 0);
  EXPECT_EQ(poll(1140), "");
  EXPECT_EQ(sender_.sends, 5) << "no replay during the wait";
  EXPECT_EQ(latest().state, CommandState::kSent);
  EXPECT_EQ(poll(6100), command_failed(CommandKind::kNext, "rate_limited"));
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(commands_.in_flight(), nullptr);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsWhenItsRenewalFails) {
  hold_command(CommandKind::kNext);
  EXPECT_EQ(respond(1130, 503, ""),
            failed("http_503") + command_failed(CommandKind::kNext, "renewal_failed"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kUpstreamRejected);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(commands_.in_flight(), nullptr);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsWhenItsRenewalTimesOut) {
  hold_command(CommandKind::kPrev);
  EXPECT_EQ(fail(1130, Failure::kTimeout),
            failed("timeout") + command_failed(CommandKind::kPrev, "renewal_failed"));
  EXPECT_EQ(latest().error, ApiError::kUpstreamRejected);
  EXPECT_EQ(commands_.in_flight(), nullptr);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsWhenItsRenewalCannotConnect) {
  start_playing(1000);
  enqueue(CommandKind::kPlay, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(respond(1110, 401, ""), "");
  sender_.result = SendResult::kNoConnection;
  EXPECT_EQ(poll(1120),
            failed("connection") + command_failed(CommandKind::kPlay, "renewal_failed"));
  EXPECT_EQ(latest().error, ApiError::kUpstreamRejected);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(commands_.in_flight(), nullptr);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsWhenItsRenewalIsRateLimited) {
  hold_command(CommandKind::kNext);
  EXPECT_EQ(respond(1130, 429, "", "Retry-After: 30\r\n"),
            rate_limited(30) + command_failed(CommandKind::kNext, "renewal_failed"));
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(1130), 30U);
}

// A renewal's 429 without a usable Retry-After is a rate limit all the same.
TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsRateLimitedWhenItsRenewalGetsAnyRateLimit) {
  hold_command(CommandKind::kNext);
  EXPECT_EQ(respond(1130, 429, "", "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n"),
            rate_limited(1) + command_failed(CommandKind::kNext, "renewal_failed"));
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
}

TEST_F(UpstreamDispatcherCommandTest, HeldCommandFailsWhenAuthorizationExpires) {
  hold_command(CommandKind::kNext);
  EXPECT_EQ(respond(1130, 400, fixture("token_invalid_grant.json")),
            std::string(kExpired) + command_failed(CommandKind::kNext, "auth_expired"));
  EXPECT_EQ(latest().error, ApiError::kAuthExpired);
  EXPECT_EQ(commands_.in_flight(), nullptr);
  EXPECT_EQ(model_.status(), core::Status::kAuthExpired);
}

TEST_F(UpstreamDispatcherCommandTest, InvalidGrantFailsEveryQueuedCommand) {
  start_playing(1000);
  const std::uint64_t t = kRenewAfterMs;
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  enqueue(CommandKind::kVolume, t + 10);
  enqueue(CommandKind::kNext, t + 20);
  enqueue(CommandKind::kDevice, t + 30);
  EXPECT_EQ(respond(t + 40, 400, fixture("token_invalid_grant.json")),
            std::string(kExpired) + command_failed(CommandKind::kVolume, "auth_expired") +
                command_failed(CommandKind::kNext, "auth_expired") +
                command_failed(CommandKind::kDevice, "auth_expired"));
  for (const core::CommandClass command_class : {core::CommandClass::kTransport,
                                                 core::CommandClass::kVolume,
                                                 core::CommandClass::kDevice}) {
    EXPECT_EQ(latest(command_class).state, CommandState::kFailed);
    EXPECT_EQ(latest(command_class).error, ApiError::kAuthExpired);
  }
  EXPECT_FALSE(commands_.waiting());
  // New commands are refused from now on.
  EXPECT_EQ(core::check_transport(model_.status(), core::active_device(model_)),
            ApiError::kAuthExpired);
  EXPECT_EQ(poll(t + 50), "");
  EXPECT_EQ(sender_.sends, 4);
}

// --- The shared rate-limit wait and outages -----------------------------------

// The I/O matrix's poll row: playing, the poll at 3500 gets a 429 with
// Retry-After: 8.
TEST_F(UpstreamDispatcherCommandTest, PollRateLimitHoldsEveryRequestAndShowsUntilTheWaitEnds) {
  start_playing(1000);  // The device poll is next due at 11000.
  const std::uint32_t seq = model_.seq();
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_EQ(respond(3500, 429, "", "Retry-After: 8\r\n"), poll_rate_limited(8));
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.seq(), seq + 1);
  EXPECT_EQ(model_.retry_after_s(4000), 8U);
  EXPECT_EQ(model_.retry_after_s(4600), 7U);
  ASSERT_TRUE(model_.track()) << "only the status changed";
  EXPECT_EQ(model_.last_success_ms(), 1000U);

  for (const std::uint64_t now_ms :
       {std::uint64_t{4000}, std::uint64_t{11000}, std::uint64_t{11499}}) {
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms), "") << now_ms;
  }
  EXPECT_EQ(sender_.sends, 4) << "nothing went during the wait";
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);

  // Its end brings the playback status back, and the polls go, the device
  // poll due since 11000 first.
  answer_device_poll(11500);
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  EXPECT_EQ(model_.seq(), seq + 2);
  EXPECT_EQ(poll(11500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// The I/O matrix's command row: a command answered 429 with Retry-After: 30.
TEST_F(UpstreamDispatcherCommandTest, CommandRateLimitHoldsEveryRequestForItsRetryAfter) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  EXPECT_EQ(respond(1200, 429, "", "Retry-After: 30\r\n"),
            command_failed(CommandKind::kNext, "http_429"));
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(1200), 30U);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 1U);

  // A command queued meanwhile is never sent, and no poll goes either.
  enqueue(CommandKind::kPause, 2000);
  poller_.state_read(6999);
  EXPECT_EQ(poll(6999), "");
  EXPECT_EQ(poll(7000), command_failed(CommandKind::kPause, "rate_limited"));
  EXPECT_EQ(latest().state, CommandState::kFailed);
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  poller_.state_read(31199);
  EXPECT_EQ(poll(31199), "");
  EXPECT_EQ(sender_.sends, 4);

  answer_device_poll(31200);
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
  EXPECT_EQ(poll(31200), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// A 429 without a usable Retry-After: none at all, or an HTTP date.
struct UnusableRetryAfter {
  const char* label;
  const char* headers;
};

void PrintTo(const UnusableRetryAfter& retry_after, std::ostream* out) {
  *out << retry_after.label;
}

// Each kind of request: its 429 waits the rate-limit Backoff's first delay,
// exactly 1 s, and nothing goes meanwhile.
class UpstreamDispatcherUnusableRetryAfterTest
    : public UpstreamDispatcherCommandTest,
      public ::testing::WithParamInterface<UnusableRetryAfter> {};

TEST_P(UpstreamDispatcherUnusableRetryAfterTest, RenewalWaitsTheFirstBackoffDelay) {
  grant(0);
  poller_.state_read(kRenewAfterMs);
  ASSERT_EQ(poll(kRenewAfterMs), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(kRenewAfterMs, 429, "", GetParam().headers), rate_limited(1));
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(kRenewAfterMs), 1U);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 1U);
  EXPECT_TRUE(tokens_.authorized(kRenewAfterMs + 999));
  EXPECT_EQ(poll(kRenewAfterMs + 999), "") << "not even the polls due meanwhile";
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(poll(kRenewAfterMs + 1000), "");
  ASSERT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
}

TEST_P(UpstreamDispatcherUnusableRetryAfterTest, PlaybackPollWaitsTheFirstBackoffDelay) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  EXPECT_EQ(respond(3500, 429, "", GetParam().headers), poll_rate_limited(1));
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(3500), 1U);
  enqueue(CommandKind::kNext, 4000);
  EXPECT_EQ(poll(4499), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(4500), "");
  ASSERT_EQ(sender_.sends, 5);
  expect_sent("POST", kNextTarget);
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
}

TEST_P(UpstreamDispatcherUnusableRetryAfterTest, DevicePollWaitsTheFirstBackoffDelay) {
  start_playing(1000, fixture("devices_list.json"));
  poller_.state_read(11000);
  ASSERT_EQ(poll(11000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(respond(11000, 429, "", GetParam().headers), devices_rate_limited(1));
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.devices().size(), 4U);
  // The playback poll, due since 3500, goes once the wait ends; the device
  // poll still waits its 10 s.
  EXPECT_EQ(poll(11999), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(12000), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_FALSE(poller_.devices_due(20999));
  EXPECT_TRUE(poller_.devices_due(21000));
}

TEST_P(UpstreamDispatcherUnusableRetryAfterTest, CommandWaitsTheFirstBackoffDelay) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  EXPECT_EQ(respond(1200, 429, "", GetParam().headers),
            command_failed(CommandKind::kNext, "http_429"));
  EXPECT_EQ(latest().error, ApiError::kRateLimited);
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(1200), 1U);
  enqueue(CommandKind::kPause, 1300);
  EXPECT_EQ(poll(2199), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(2200), "");
  ASSERT_EQ(sender_.sends, 5);
  expect_sent("PUT", kPauseTarget);
}

INSTANTIATE_TEST_SUITE_P(
    RetryAfters, UpstreamDispatcherUnusableRetryAfterTest,
    ::testing::Values(UnusableRetryAfter{"None", ""},
                      UnusableRetryAfter{"HttpDate",
                                         "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n"}),
    [](const ::testing::TestParamInfo<UnusableRetryAfter>& info) {
      return std::string(info.param.label);
    });

// The I/O matrix's "before success" row.
TEST_F(UpstreamDispatcherTest, AFailedRenewalBeforeTheFirstPollShowsOfflineUntilAUsablePlaybackReply) {
  poller_.state_read(0);
  ASSERT_EQ(poll(0), "");
  EXPECT_EQ(fail(0, Failure::kConnectionLost), failed("connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  EXPECT_EQ(model_.seq(), 1U);

  // A renewal or a device poll that succeeds confirms nothing about playback.
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(respond(1000, 200, fixture("token_granted.json")), kRenewed);
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  answer_device_poll(1010);
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  ASSERT_EQ(poll(1020), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(1030, 200, fixture("player_playing.json")), "");
  EXPECT_EQ(model_.status(), core::Status::kPlaying);
}

// The recovery row: the outage lasts while Wi-Fi is down, and the first
// usable playback reply once it is back ends it and resets the poll's
// Backoff.
TEST_F(UpstreamDispatcherCommandTest, AnOutageEndsWithTheFirstUsablePlaybackReplyOnceUpstreamIsBack) {
  start_playing(1000);
  poller_.state_read(3500);
  ASSERT_EQ(poll(3500), "");
  ASSERT_EQ(fail(3600, Failure::kConnectionLost), poll_failed("connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  EXPECT_EQ(poller_.playback_retry().failures, 1U);
  for (const std::uint64_t now_ms : {std::uint64_t{6100}, std::uint64_t{20000}}) {
    poller_.state_read(now_ms);
    EXPECT_EQ(poll(now_ms, false), "") << now_ms;
  }
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(model_.status(), core::Status::kOffline);

  poller_.state_read(20010);
  answer_device_poll(20010);
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  ASSERT_EQ(poll(20020), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(20030, 200, fixture("player_paused.json")), "");
  EXPECT_EQ(model_.status(), core::Status::kPaused);
  EXPECT_EQ(poller_.playback_retry().failures, 0U);
}

// A command's outage counts as much as a poll's, and a command or device poll
// that succeeds later ends nothing.
TEST_F(UpstreamDispatcherCommandTest, ACommandsOutageStandsUntilAUsablePlaybackReply) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(fail(1200, Failure::kTimeout), command_failed(CommandKind::kNext, "timeout"));
  EXPECT_EQ(model_.status(), core::Status::kSpotifyUnavailable);
  // Commands are still accepted while Spotify isn't responding.
  EXPECT_EQ(core::check_transport(model_.status(), core::active_device(model_)), std::nullopt);
  enqueue(CommandKind::kPause, 1300);
  ASSERT_EQ(poll(1300), "");
  ASSERT_EQ(respond(1400, 204, ""), "");
  EXPECT_EQ(latest().state, CommandState::kDone);
  EXPECT_EQ(model_.status(), core::Status::kSpotifyUnavailable);
  answer_device_poll(3500);
  EXPECT_EQ(model_.status(), core::Status::kSpotifyUnavailable);
  ASSERT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3600, 200, fixture("player_paused.json")), "");
  EXPECT_EQ(model_.status(), core::Status::kPaused);
}

// A connection that cannot be made is offline, whatever the request; then
// OFFLINE refuses commands.
TEST_F(UpstreamDispatcherCommandTest, ARequestThatCannotBeSentIsOffline) {
  start_playing(1000);
  enqueue(CommandKind::kNext, 1100);
  sender_.result = SendResult::kNoConnection;
  ASSERT_EQ(poll(1100), command_failed(CommandKind::kNext, "connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline);
  EXPECT_EQ(core::check_transport(model_.status(), core::active_device(model_)),
            ApiError::kOffline);
  EXPECT_EQ(model_.seq(), 2U) << "reported once";
}

// --- Device poll -----------------------------------------------------------------

// The devices in devices_list.json: the first is the device player_playing.json
// plays on, and the third is restricted.
constexpr std::string_view kPlayingId = "0000000000000000000000000000000000000001";
constexpr std::string_view kPhoneId = "0000000000000000000000000000000000000002";
constexpr std::string_view kKitchenId = "0000000000000000000000000000000000000003";
constexpr std::string_view kCastId = "0000000000000000000000000000000000000004";
// A track playing on the phone.
constexpr std::string_view kPlayingOnPhone =
    R"({"is_playing":true,"progress_ms":1000,"item":null,"device":{)"
    R"("id":"0000000000000000000000000000000000000002","is_active":true,"is_restricted":false,)"
    R"("name":"Placeholder Phone","type":"Smartphone","supports_volume":false,)"
    R"("volume_percent":null}})";

// The model's device IDs in order, the active one marked with "*".
std::vector<std::string> listed(const core::PlaybackModel& model) {
  std::vector<std::string> ids;
  for (const core::PlaybackModel::Device& device : model.devices()) {
    ids.push_back(std::string(device.id.view()) + (device.active ? "*" : ""));
  }
  return ids;
}

std::string active(std::string_view id) { return std::string(id) + "*"; }

TEST_F(UpstreamDispatcherTest, DevicePollGoesFirstWithTheBearerHeaderAndNoBody) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_TRUE(poller_.poll_due(1000)) << "the playback poll is due too";
  EXPECT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.sends, 2);
  EXPECT_EQ(sender_.last_host, Host::kApi);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(sender_.last_headers, "Authorization: Bearer fake-access-token-marker-1\r\n");
  EXPECT_EQ(sender_.last_body, "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_TRUE(poller_.devices_in_flight());
  EXPECT_FALSE(poller_.in_flight());

  // One request at a time: the playback poll waits for it.
  EXPECT_EQ(poll(1010), "");
  EXPECT_EQ(sender_.sends, 2);
  EXPECT_EQ(respond(1020, 200, fixture("devices_list.json")), "")
      << "a successful device poll prints nothing";
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_EQ(listed(model_), (std::vector<std::string>{std::string(kPlayingId),
                                                      std::string(kPhoneId),
                                                      std::string(kKitchenId),
                                                      std::string(kCastId)}));
  EXPECT_EQ(model_.devices()[0].name.view(), "Placeholder Computer");
  EXPECT_EQ(model_.status(), core::Status::kStarting);
  EXPECT_FALSE(model_.last_success_ms());
  EXPECT_EQ(model_.seq(), 1U);

  // Then the playback poll, whose device takes its listed entry's place.
  EXPECT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(1040, 200, fixture("player_playing.json")), "");
  EXPECT_EQ(listed(model_), (std::vector<std::string>{active(kPlayingId), std::string(kPhoneId),
                                                      std::string(kKitchenId),
                                                      std::string(kCastId)}));
  EXPECT_EQ(model_.devices()[0].name.view(), "Placeholder Speaker");
  EXPECT_EQ(model_.active_device_id().view(), kPlayingId);
}

TEST_F(UpstreamDispatcherTest, NextDevicePollGoes10sAfterTheLastOneSettled) {
  send_first_poll(1000);
  ASSERT_EQ(respond(1000, 200, fixture("player_playing.json")), "");
  // The playback polls carry on every 2.5 s meanwhile.
  for (const std::uint64_t now_ms :
       {std::uint64_t{3500}, std::uint64_t{6000}, std::uint64_t{8500}}) {
    poller_.state_read(now_ms);
    ASSERT_EQ(poll(now_ms), "");
    ASSERT_EQ(sender_.last_target, kPlayerTarget);
    ASSERT_EQ(respond(now_ms, 200, fixture("player_playing.json")), "");
  }
  poller_.state_read(10999);
  EXPECT_EQ(poll(10999), "");
  EXPECT_EQ(sender_.sends, 6);
  // Both are due at 11 s: the device poll goes first.
  answer_device_poll(11000);
  EXPECT_EQ(poll(11000), "");
  ASSERT_EQ(sender_.sends, 8);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherTest, DevicePollThatIsRefusedOrCannotConnect) {
  grant(0);
  poller_.state_read(1000);
  // A refusal is no attempt: silent, and the poll stays due.
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(1000), "");
  EXPECT_TRUE(poller_.devices_due(1000));

  sender_.result = SendResult::kNoConnection;
  const std::uint32_t seq = model_.seq();
  EXPECT_EQ(poll(1010), devices_failed("connection"));
  EXPECT_EQ(model_.status(), core::Status::kOffline) << "no internet path";
  EXPECT_EQ(model_.seq(), seq + 1);
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_FALSE(sender_.awaiting_callback());
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_FALSE(scheduler_.holding());

  // The playback poll goes next, and the device poll waits 10 s.
  sender_.result = SendResult::kAccepted;
  EXPECT_EQ(poll(1020), "");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_FALSE(poller_.devices_due(11009));
  EXPECT_TRUE(poller_.devices_due(11010));
}

TEST_F(UpstreamDispatcherTest, RateLimitedDevicePollHoldsBothPolls) {
  send_first_poll(1000, fixture("devices_list.json"));
  ASSERT_EQ(respond(1000, 200, fixture("player_playing.json")), "");
  const std::uint32_t seq = model_.seq();
  poller_.state_read(11000);
  ASSERT_EQ(poll(11000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(respond(11000, 429, "", "Retry-After: 30\r\n"), devices_rate_limited(30));
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_EQ(model_.status(), core::Status::kRateLimited);
  EXPECT_EQ(model_.seq(), seq + 1) << "only the status changed";
  EXPECT_EQ(model_.devices().size(), 4U);

  // Neither poll goes before the wait ends; the playback poll was due long
  // before.
  poller_.state_read(40999);
  EXPECT_EQ(poll(40999), "");
  EXPECT_EQ(sender_.sends, 4);
  answer_device_poll(41000, fixture("devices_list.json"));
  EXPECT_EQ(poll(41000), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);

  // A wait under 10 s still waits 10 s, and 0 counts as 1 s.
  ASSERT_EQ(respond(41000, 200, fixture("player_playing.json")), "");
  poller_.state_read(51000);
  ASSERT_EQ(poll(51000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(respond(51000, 429, "", "Retry-After: 0\r\n"), devices_rate_limited(1));
  EXPECT_FALSE(poller_.devices_due(60999));
  EXPECT_TRUE(poller_.devices_due(61000));
}

// A device poll reply or failure that settles it as failed.
class UpstreamDispatcherDevicePollFailureTest
    : public UpstreamDispatcherTest,
      public ::testing::WithParamInterface<PollFailure> {};

TEST_P(UpstreamDispatcherDevicePollFailureTest, KeepsTheListAndWaits10s) {
  const PollFailure& failure = GetParam();
  send_first_poll(1000, fixture("devices_list.json"));
  ASSERT_EQ(respond(1000, 200, fixture("player_playing.json")), "");
  const std::uint32_t seq = model_.seq();
  const std::vector<std::string> before = listed(model_);
  ASSERT_EQ(before.size(), 4U);

  poller_.state_read(11000);
  ASSERT_EQ(poll(11000), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  const std::string printed = failure.status == 0
                                  ? fail(11000, failure.failure)
                                  : respond(11000, failure.status, failure.body, failure.headers);
  EXPECT_EQ(printed, devices_failed(failure.reason));
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(listed(model_), before);
  EXPECT_EQ(model_.status(), failure.outage);
  EXPECT_EQ(model_.seq(), seq + 1) << "only the status changed";
  EXPECT_EQ(model_.last_success_ms(), 1000U);

  // A first failure waits 10 s; the playback poll due since 3.5 s goes now.
  EXPECT_FALSE(poller_.devices_due(20999));
  EXPECT_TRUE(poller_.devices_due(21000));
  EXPECT_EQ(poll(11010), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

INSTANTIATE_TEST_SUITE_P(
    Failures, UpstreamDispatcherDevicePollFailureTest,
    ::testing::Values(
        PollFailure{"Timeout", 0, Failure::kTimeout, "", "", "timeout", kUnavailable},
        PollFailure{"ConnectionLost", 0, Failure::kConnectionLost, "", "", "connection", kOffline},
        PollFailure{"ServerError", 503, Failure::kTimeout, "", "<html>busy</html>", "http_503",
                    kUnavailable},
        PollFailure{"NoContent", 204, Failure::kTimeout, "", "", "http_204", kUnavailable},
        PollFailure{"NotFound", 404, Failure::kTimeout, "", "", "http_404", kUnavailable},
        PollFailure{"NotJson", 200, Failure::kTimeout, "", "<html>busy</html>", "unusable_reply",
                    kUnavailable},
        PollFailure{"WithoutDevices", 200, Failure::kTimeout, "", R"({"device":[]})",
                    "unusable_reply", kUnavailable},
        PollFailure{"DevicesNotAnArray", 200, Failure::kTimeout, "", R"({"devices":{}})",
                    "unusable_reply", kUnavailable}),
    [](const ::testing::TestParamInfo<PollFailure>& info) { return std::string(info.param.label); });

TEST_F(UpstreamDispatcherTest, DevicePollGetsOneRenewalAndOneReplayAfterA401) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(respond(1000, 401, ""), "");
  EXPECT_TRUE(poller_.devices_in_flight()) << "the same poll is still in flight";
  EXPECT_TRUE(scheduler_.holding());

  // The renewal goes out at once, then the same poll with the new token.
  EXPECT_EQ(poll(1010), "");
  ASSERT_EQ(sender_.sends, 3);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(1020, 200, fixture("token_granted_rotated.json")), kRenewed);
  EXPECT_EQ(poll(1030), kSaved);
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(sender_.last_headers, "Authorization: Bearer fake-access-token-marker-2\r\n");
  EXPECT_EQ(sender_.last_body, "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(respond(1040, 200, fixture("devices_list.json")), "");
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_EQ(model_.devices().size(), 4U);

  // One device poll, settled at 1040; the playback poll goes next.
  EXPECT_FALSE(poller_.devices_due(11039));
  EXPECT_TRUE(poller_.devices_due(11040));
  poller_.poll_now(1040);
  EXPECT_EQ(poll(1050), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(1060, 200, fixture("player_playing.json")), "");

  EXPECT_EQ(poll(3529), "");
  EXPECT_EQ(sender_.sends, 5) << "the forced device poll waits 2.5 s after its replay";
  EXPECT_EQ(poll(3530), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
}

TEST_F(UpstreamDispatcherTest, A401OnTheReplayFailsTheDevicePoll) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(respond(1040, 401, ""), devices_failed("http_401"));
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_FALSE(scheduler_.holding());
}

// A replayed device poll stops being held once it goes out, so a renewal that
// fails later has nothing to drop, and the device poll due by then goes at
// once.
TEST_F(UpstreamDispatcherTest, AnsweredDevicePollReplayLeavesNothingForALaterFailedRenewalToDrop) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");  // The renewal: the next is due kRenewAfterMs later.
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  ASSERT_EQ(poll(1030), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(1040, 200, fixture("devices_list.json")), "");

  const std::uint64_t t = 1010 + kRenewAfterMs;
  poller_.state_read(t);
  ASSERT_TRUE(poller_.devices_due(t));
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(t + 10, 503, ""), failed("http_503"));

  // The access token is still valid, so the due device poll goes next.
  EXPECT_TRUE(poller_.devices_due(t + 20));
  EXPECT_EQ(poll(t + 20), "");
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_TRUE(poller_.devices_in_flight());
}

// A device-poll replay that cannot connect stops being held as well.
TEST_F(UpstreamDispatcherTest, DevicePollReplayThatCannotConnectLeavesNothingForALaterFailedRenewalToDrop) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  ASSERT_EQ(respond(1020, 200, fixture("token_granted.json")), kRenewed);
  sender_.result = SendResult::kNoConnection;
  ASSERT_EQ(poll(1030), devices_failed("connection"));
  sender_.result = SendResult::kAccepted;
  ASSERT_FALSE(poller_.devices_in_flight());
  ASSERT_FALSE(scheduler_.holding());

  // The renewal sent at 1010 is due again kRenewAfterMs later, and fails.
  const std::uint64_t t = 1010 + kRenewAfterMs;
  poller_.state_read(t);
  ASSERT_TRUE(poller_.devices_due(t));
  ASSERT_EQ(poll(t), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(t + 10, 503, ""), failed("http_503"));

  // The access token is still valid, so the due device poll goes next.
  EXPECT_TRUE(poller_.devices_due(t + 20));
  EXPECT_EQ(poll(t + 20), "");
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_TRUE(poller_.devices_in_flight());
}

TEST_F(UpstreamDispatcherTest, HeldDevicePollFailsSilentlyWhenTheRenewalFails) {
  grant(0);
  poller_.state_read(1000);
  ASSERT_EQ(poll(1000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(1000, 401, ""), "");
  ASSERT_EQ(poll(1010), "");
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  // Only the renewal's line: the dropped device poll adds none.
  EXPECT_EQ(respond(1020, 503, ""), failed("http_503"));
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_TRUE(model_.devices().empty());

  // It settled as a failure: the next one waits 10 s, and nothing is
  // replayed. The renewal is retried 1 s later.
  EXPECT_FALSE(poller_.devices_due(11019));
  EXPECT_TRUE(poller_.devices_due(11020));
  EXPECT_EQ(poll(2019), "");
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(poll(2020), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_host, Host::kAccounts);
}

TEST_F(UpstreamDispatcherTest, HeldDevicePollIsDroppedWhenAuthorizationExpires) {
  send_first_poll(1000, fixture("devices_list.json"));
  ASSERT_EQ(respond(1000, 200, fixture("player_playing.json")), "");
  poller_.state_read(11000);
  ASSERT_EQ(poll(11000), "");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(11000, 401, ""), "");
  ASSERT_EQ(poll(11010), "");
  EXPECT_EQ(respond(11020, 400, fixture("token_invalid_grant.json")), kExpired);
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_EQ(model_.status(), core::Status::kAuthExpired);
  EXPECT_TRUE(model_.devices().empty()) << "authorization expiry clears the list";
  poller_.state_read(30000);
  EXPECT_EQ(poll(30000), "");
  EXPECT_EQ(sender_.sends, 5);
}

// --- Transfer ---------------------------------------------------------------------

class UpstreamDispatcherTransferTest : public UpstreamDispatcherCommandTest {
 protected:
  // Playing on kPlayingId from both polls settled at 1000, with the phone,
  // the restricted kitchen speaker and the cast device listed too.
  void start_listing() {
    start_playing(1000, fixture("devices_list.json"));
    ASSERT_EQ(listed(model_).size(), 4U);
  }

  std::uint32_t enqueue_device(std::string_view device_id, std::uint64_t now_ms) {
    return commands_.enqueue_device(device_id, now_ms).id;
  }

  const Command& transfer() { return latest(core::CommandClass::kDevice); }

  // The last request was the transfer to `device_id`, authorized for
  // `token`, and no header was left behind once send() returned.
  void expect_transfer(std::string_view device_id, std::string_view token = kGrantedAccessToken) {
    EXPECT_EQ(sender_.last_host, Host::kApi);
    EXPECT_EQ(sender_.last_method, "PUT");
    EXPECT_EQ(sender_.last_target, "/v1/me/player");
    EXPECT_EQ(sender_.last_headers, "Authorization: Bearer " + std::string(token) +
                                        "\r\nContent-Type: application/json\r\n");
    EXPECT_EQ(sender_.last_body,
              R"({"device_ids":[")" + std::string(device_id) + R"("],"play":true})");
    EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  }

  // A device poll in flight from 11000, answered at 11020 with `devices`,
  // while a transfer to `device_id` accepted at 11010 waits behind it.
  void list_while_waiting(std::string_view device_id, std::string_view devices) {
    poller_.state_read(11000);
    ASSERT_EQ(poll(11000), "");
    ASSERT_EQ(sender_.last_target, kDevicesTarget);
    enqueue_device(device_id, 11010);
    ASSERT_EQ(poll(11010), "") << "one request at a time";
    ASSERT_EQ(respond(11020, 200, devices), "");
  }
};

TEST_F(UpstreamDispatcherTransferTest, IsAPutWithBothHeaderLinesAndTheExactBody) {
  start_listing();
  const std::uint32_t id = enqueue_device(kPhoneId, 1100);
  EXPECT_EQ(transfer().state, CommandState::kQueued);
  EXPECT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_transfer(kPhoneId);
  EXPECT_EQ(transfer().id, id);
  EXPECT_EQ(transfer().state, CommandState::kSent);

  EXPECT_EQ(respond(1200, 204, ""), "") << "a transfer that succeeds prints nothing";
  EXPECT_EQ(transfer().state, CommandState::kDone);
  EXPECT_EQ(transfer().error, std::nullopt);
  EXPECT_EQ(model_.active_device_id().view(), kPlayingId) << "done is not active yet";

  // The device poll, then the playback poll, honor the 2.5 s send gaps.
  answer_device_poll(3500, fixture("devices_list.json"));
  EXPECT_EQ(listed(model_)[0], active(kPlayingId));
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3600, 200, kPlayingOnPhone), "");
  EXPECT_EQ(listed(model_), (std::vector<std::string>{std::string(kPlayingId), active(kPhoneId),
                                                      std::string(kKitchenId),
                                                      std::string(kCastId)}));
  EXPECT_EQ(model_.active_device_id().view(), kPhoneId);
}

TEST_F(UpstreamDispatcherTransferTest, ToTheActiveDeviceIsSentToo) {
  start_listing();
  enqueue_device(kPlayingId, 1100);
  EXPECT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_transfer(kPlayingId);
}

TEST_F(UpstreamDispatcherTransferTest, RefusedTransferStaysQueuedAndGoesOnceAccepted) {
  start_listing();
  enqueue_device(kPhoneId, 1100);
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(1100), "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(transfer().state, CommandState::kQueued);
  sender_.result = SendResult::kNotTrusted;
  EXPECT_EQ(poll(1200), "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(transfer().state, CommandState::kQueued);
  EXPECT_EQ(commands_.in_flight(), nullptr);

  sender_.result = SendResult::kAccepted;
  EXPECT_EQ(poll(1300), "");
  expect_transfer(kPhoneId);
  EXPECT_EQ(transfer().state, CommandState::kSent);
}

TEST_F(UpstreamDispatcherTransferTest, TargetGoneAtDispatchFailsUnsent) {
  start_listing();
  list_while_waiting(kPhoneId, kNoDevices);
  const int sends = sender_.sends;
  EXPECT_EQ(poll(11030), command_failed(CommandKind::kDevice, "device_gone"));
  EXPECT_EQ(sender_.sends, sends);
  EXPECT_EQ(transfer().state, CommandState::kFailed);
  EXPECT_EQ(transfer().error, ApiError::kNoActiveDevice);
  // The playback poll goes next.
  EXPECT_EQ(poll(11040), "");
  ASSERT_EQ(sender_.sends, sends + 1);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

TEST_F(UpstreamDispatcherTransferTest, TargetRestrictedAtDispatchFailsUnsent) {
  start_listing();
  const std::string restricted_phone =
      R"({"devices":[{"id":"0000000000000000000000000000000000000002","is_restricted":true,)"
      R"("name":"Placeholder Phone","type":"Smartphone"}]})";
  list_while_waiting(kPhoneId, restricted_phone);
  const int sends = sender_.sends;
  EXPECT_EQ(poll(11030), command_failed(CommandKind::kDevice, "restricted_device"));
  EXPECT_EQ(sender_.sends, sends);
  EXPECT_EQ(transfer().state, CommandState::kFailed);
  EXPECT_EQ(transfer().error, ApiError::kRestrictedDevice);
}

TEST_F(UpstreamDispatcherTransferTest, TargetWithoutAnIdIsNeverSent) {
  start_listing();
  enqueue(CommandKind::kDevice, 1100);
  EXPECT_EQ(poll(1100), command_failed(CommandKind::kDevice, "device_gone"));
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(transfer().error, ApiError::kNoActiveDevice);
}

class UpstreamDispatcherTransferFailureTest
    : public UpstreamDispatcherTransferTest,
      public ::testing::WithParamInterface<CommandFailure> {};

TEST_P(UpstreamDispatcherTransferFailureTest, FailsTheTransferAndLeavesTheRest) {
  const CommandFailure& failure = GetParam();
  start_listing();
  const std::uint32_t seq = model_.seq();
  enqueue_device(kPhoneId, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  const std::string printed = failure.status == 0
                                  ? fail(1200, failure.failure)
                                  : respond(1200, failure.status, failure.body, failure.headers);
  EXPECT_EQ(printed, command_failed(CommandKind::kDevice, failure.reason));
  EXPECT_EQ(transfer().state, CommandState::kFailed);
  EXPECT_EQ(transfer().error, failure.error);
  EXPECT_EQ(commands_.in_flight(), nullptr);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), failure.after);
  EXPECT_EQ(model_.seq(), seq_after(failure, seq));

  // Polling carries on as before: the next poll is still due at 3500.
  poller_.state_read(3499);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

INSTANTIATE_TEST_SUITE_P(Outcomes, UpstreamDispatcherTransferFailureTest,
                         ::testing::ValuesIn(kCommandFailures), failure_name);

TEST_F(UpstreamDispatcherTransferTest, GetsOneRenewalAndOneReplayOfTheSameRequestAfterA401) {
  start_listing();
  enqueue_device(kPhoneId, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(respond(1110, 401, ""), "");
  ASSERT_TRUE(scheduler_.holding());
  EXPECT_EQ(transfer().state, CommandState::kSent);
  ASSERT_EQ(poll(1120), "");
  ASSERT_EQ(sender_.sends, 5);
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(1130, 200, fixture("token_granted_rotated.json")), kRenewed);

  EXPECT_EQ(poll(1140), kSaved);
  ASSERT_EQ(sender_.sends, 6);
  expect_transfer(kPhoneId, kRotatedAccessToken);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(respond(1150, 204, ""), "");
  EXPECT_EQ(transfer().state, CommandState::kDone);
}

// --- Volume -----------------------------------------------------------------------

constexpr std::string_view kVolumeTarget30 = "/v1/me/player/volume?volume_percent=30";
constexpr std::string_view kVolumeTarget70 = "/v1/me/player/volume?volume_percent=70";

// A track playing on player_playing.json's speaker, active and not
// restricted, with `supports_volume` and `volume_percent` as given.
std::string playing_on_speaker(bool supports_volume, std::string_view volume_percent) {
  return R"({"is_playing":true,"progress_ms":1000,"item":null,"device":{)"
         R"("id":"0000000000000000000000000000000000000001","is_active":true,)"
         R"("is_restricted":false,"name":"Placeholder Speaker","type":"Speaker",)"
         R"("supports_volume":)" +
         std::string(supports_volume ? "true" : "false") + R"(,"volume_percent":)" +
         std::string(volume_percent) + "}}";
}

class UpstreamDispatcherVolumeTest : public UpstreamDispatcherCommandTest {
 protected:
  std::uint32_t enqueue_volume(std::uint8_t percent, std::uint64_t now_ms) {
    return commands_.enqueue_volume(percent, now_ms).id;
  }

  const Command& volume() { return latest(core::CommandClass::kVolume); }

  // The model's level, or -1 when it is unknown.
  int level() const {
    const std::optional<std::uint8_t> percent = model_.volume().percent;
    return percent ? *percent : -1;
  }

  // While playing at 59 from both polls settled at 1000, the playback poll
  // due at 3500 goes, a volume command for 30 accepted at 3510 waits behind
  // it, and Spotify answers the poll at 3520 with `status` and `body`.
  void answer_poll_while_waiting(int status, std::string_view body) {
    start_playing(1000);
    poller_.state_read(3500);
    ASSERT_EQ(poll(3500), "");
    ASSERT_EQ(sender_.last_target, kPlayerTarget);
    enqueue_volume(30, 3510);
    ASSERT_EQ(poll(3510), "") << "one request at a time";
    ASSERT_EQ(respond(3520, status, body), "");
  }

  // The volume command waiting since 3510 fails at 3530 without being sent,
  // with `error` and the line for `reason`.
  void expect_failed_unsent(ApiError error, std::string_view reason) {
    const int sends = sender_.sends;
    EXPECT_EQ(poll(3530), command_failed(CommandKind::kVolume, reason));
    EXPECT_EQ(sender_.sends, sends);
    EXPECT_EQ(volume().state, CommandState::kFailed);
    EXPECT_EQ(volume().error, error);
    EXPECT_EQ(commands_.in_flight(), nullptr);
  }
};

TEST_F(UpstreamDispatcherVolumeTest, IsAPutOfTheLevelWithOnlyTheBearerHeaderAndNoBody) {
  start_playing(1000);
  ASSERT_EQ(level(), 59);
  const std::uint32_t id = enqueue_volume(30, 1100);
  EXPECT_EQ(volume().state, CommandState::kQueued);
  EXPECT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_sent("PUT", kVolumeTarget30);
  EXPECT_EQ(volume().id, id);
  EXPECT_EQ(volume().state, CommandState::kSent);

  EXPECT_EQ(respond(1200, 204, ""), "") << "a volume command that succeeds prints nothing";
  EXPECT_EQ(volume().state, CommandState::kDone);
  EXPECT_EQ(volume().error, std::nullopt);
  EXPECT_EQ(level(), 59) << "done is no change yet";

  // The device poll, then the playback poll, honor the 2.5 s send gaps.
  answer_device_poll(3500);
  EXPECT_EQ(level(), 59);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3600, 200, playing_on_speaker(true, "30")), "");
  EXPECT_EQ(level(), 30);
  EXPECT_EQ(volume().state, CommandState::kDone);
}

TEST_F(UpstreamDispatcherVolumeTest, RefusedSendStaysQueuedAndGoesOnceAccepted) {
  start_playing(1000);
  enqueue_volume(30, 1100);
  sender_.result = SendResult::kBusy;
  EXPECT_EQ(poll(1100), "");
  EXPECT_TRUE(all_zero(sender_.last_headers_view)) << "the header outlived send()";
  EXPECT_EQ(volume().state, CommandState::kQueued);
  sender_.result = SendResult::kNotTrusted;
  EXPECT_EQ(poll(1200), "");
  EXPECT_EQ(volume().state, CommandState::kQueued);
  EXPECT_EQ(commands_.in_flight(), nullptr);

  sender_.result = SendResult::kAccepted;
  EXPECT_EQ(poll(1300), "");
  expect_sent("PUT", kVolumeTarget30);
  EXPECT_EQ(volume().state, CommandState::kSent);
}

TEST_F(UpstreamDispatcherVolumeTest, ALevelAboveOneHundredIsNeverSent) {
  start_playing(1000);
  enqueue_volume(101, 1100);
  EXPECT_EQ(poll(1100), command_failed(CommandKind::kVolume, "connection"));
  EXPECT_EQ(sender_.sends, 3);
  EXPECT_EQ(volume().state, CommandState::kFailed);
  EXPECT_EQ(volume().error, ApiError::kOffline);
}

TEST_F(UpstreamDispatcherVolumeTest, NoActiveDeviceAtDispatchFailsUnsent) {
  answer_poll_while_waiting(204, "");  // Nothing plays anywhere now.
  ASSERT_EQ(core::active_device(model_), nullptr);
  expect_failed_unsent(ApiError::kNoActiveDevice, "no_active_device");
}

TEST_F(UpstreamDispatcherVolumeTest, RestrictedDeviceAtDispatchFailsUnsent) {
  answer_poll_while_waiting(200, kRestrictedReply);
  ASSERT_NE(core::active_device(model_), nullptr);
  ASSERT_TRUE(core::active_device(model_)->restricted);
  expect_failed_unsent(ApiError::kRestrictedDevice, "restricted_device");
}

TEST_F(UpstreamDispatcherVolumeTest, UnsupportedVolumeAtDispatchFailsUnsent) {
  answer_poll_while_waiting(200, playing_on_speaker(false, "50"));
  ASSERT_FALSE(model_.volume().supported);
  ASSERT_EQ(level(), 50);
  expect_failed_unsent(ApiError::kVolumeUnsupported, "volume_unsupported");
}

TEST_F(UpstreamDispatcherVolumeTest, UnknownVolumeAtDispatchFailsUnsent) {
  answer_poll_while_waiting(200, fixture("player_null_volume_and_id.json"));
  ASSERT_NE(core::active_device(model_), nullptr);
  ASSERT_TRUE(model_.volume().supported);
  ASSERT_EQ(level(), -1);
  expect_failed_unsent(ApiError::kVolumeUnsupported, "volume_unsupported");
}

class UpstreamDispatcherVolumeFailureTest
    : public UpstreamDispatcherVolumeTest,
      public ::testing::WithParamInterface<CommandFailure> {};

TEST_P(UpstreamDispatcherVolumeFailureTest, FailsTheVolumeCommandAndLeavesTheRest) {
  const CommandFailure& failure = GetParam();
  start_playing(1000);
  const std::uint32_t seq = model_.seq();
  enqueue_volume(30, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  const std::string printed = failure.status == 0
                                  ? fail(1200, failure.failure)
                                  : respond(1200, failure.status, failure.body, failure.headers);
  EXPECT_EQ(printed, command_failed(CommandKind::kVolume, failure.reason));
  EXPECT_EQ(volume().state, CommandState::kFailed);
  EXPECT_EQ(volume().error, failure.error);
  EXPECT_EQ(commands_.in_flight(), nullptr);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(model_.status(), failure.after);
  EXPECT_EQ(model_.seq(), seq_after(failure, seq));
  EXPECT_EQ(level(), 59);

  // Polling carries on as before: the next poll is still due at 3500.
  poller_.state_read(3499);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

INSTANTIATE_TEST_SUITE_P(Outcomes, UpstreamDispatcherVolumeFailureTest,
                         ::testing::ValuesIn(kCommandFailures), failure_name);

TEST_F(UpstreamDispatcherVolumeTest, GetsOneRenewalAndOneReplayOfTheSameTargetAfterA401) {
  start_playing(1000);
  enqueue_volume(30, 1100);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(respond(1110, 401, ""), "");
  ASSERT_TRUE(scheduler_.holding());
  EXPECT_EQ(volume().state, CommandState::kSent);
  ASSERT_EQ(poll(1120), "");
  ASSERT_EQ(sender_.sends, 5);
  ASSERT_EQ(sender_.last_host, Host::kAccounts);
  EXPECT_EQ(respond(1130, 200, fixture("token_granted_rotated.json")), kRenewed);

  // A newer level accepted meanwhile waits: the replay is the same request.
  enqueue_volume(70, 1135);
  EXPECT_EQ(poll(1140), kSaved);
  ASSERT_EQ(sender_.sends, 6);
  expect_sent("PUT", kVolumeTarget30, kRotatedAccessToken);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(respond(1150, 204, ""), "");
  EXPECT_EQ(volume().id, 2U);
  EXPECT_EQ(volume().state, CommandState::kQueued);
  EXPECT_EQ(poll(1160), "");
  ASSERT_EQ(sender_.sends, 7);
  expect_sent("PUT", kVolumeTarget70, kRotatedAccessToken);
}

TEST_F(UpstreamDispatcherVolumeTest, ANewerLevelSupersedesAQueuedOneThatIsNeverSent) {
  start_playing(1000);
  ASSERT_EQ(enqueue_volume(70, 1100), 1U);
  EXPECT_EQ(commands_.enqueue_volume(30, 1110).superseded_id, 1U);
  EXPECT_EQ(poll(1120), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_sent("PUT", kVolumeTarget30);
  ASSERT_EQ(respond(1130, 204, ""), "");
  EXPECT_EQ(volume().id, 2U);
  EXPECT_EQ(volume().state, CommandState::kDone);
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget) << "the superseded level never goes";
}

TEST_F(UpstreamDispatcherVolumeTest, ALevelInFlightFinishesAndTheNewerOneGoesAfterIt) {
  start_playing(1000);
  ASSERT_EQ(enqueue_volume(70, 1100), 1U);
  ASSERT_EQ(poll(1100), "");
  ASSERT_EQ(sender_.sends, 4);
  expect_sent("PUT", kVolumeTarget70);
  EXPECT_EQ(commands_.enqueue_volume(30, 1110).superseded_id, 0U)
      << "a sent command is never cancelled";
  EXPECT_EQ(poll(1120), "");
  EXPECT_EQ(sender_.sends, 4) << "one request at a time";

  ASSERT_EQ(respond(1130, 204, ""), "");
  EXPECT_EQ(volume().id, 2U);
  EXPECT_EQ(volume().state, CommandState::kQueued);
  // The newer level goes before the polls the first one made due.
  EXPECT_EQ(poll(1140), "");
  ASSERT_EQ(sender_.sends, 5);
  expect_sent("PUT", kVolumeTarget30);
  ASSERT_EQ(respond(1150, 204, ""), "");
  EXPECT_EQ(volume().state, CommandState::kDone);
  EXPECT_EQ(poll(3499), "");
  EXPECT_EQ(sender_.sends, 5);
  answer_device_poll(3500);
  EXPECT_EQ(poll(3500), "");
  ASSERT_EQ(sender_.sends, 7);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

}  // namespace
}  // namespace picoloco::adapters::spotify
