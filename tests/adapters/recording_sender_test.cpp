// The recording sender around a fake two-host sender: what it records for
// each request, when, and that every callback still reaches its listener,
// after the record.

#include "adapters/spotify/recording_sender.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "core/upstream_outcomes.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_upstream_sender.hpp"
#include "mongoose.h"

namespace picoloco::adapters::spotify {
namespace {

using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using SendResult = UpstreamSender::SendResult;

// Holds one accepted request per host, as the real transport may, and
// answers each with `result`.
class TwoHostSender final : public UpstreamSender {
 public:
  SendResult send(Host host, std::string_view method, std::string_view target,
                  std::string_view headers, std::string_view body, Listener& listener) override {
    ++sends;
    last_request = std::string(method) + " " + std::string(target) + " " + std::string(headers) +
                   std::string(body);
    if (result == SendResult::kAccepted) {
      pending_[index(host)] = &listener;
    }
    return result;
  }

  void respond(Host host, int status) {
    const tests::HttpResponse response(status, "{}");
    ASSERT_TRUE(response.parsed());
    ASSERT_NE(pending_[index(host)], nullptr);
    std::exchange(pending_[index(host)], nullptr)->on_response(response.message());
  }

  void fail(Host host, Failure failure) {
    ASSERT_NE(pending_[index(host)], nullptr);
    std::exchange(pending_[index(host)], nullptr)->on_failure(failure);
  }

  SendResult result = SendResult::kAccepted;
  int sends = 0;
  std::string last_request;

 private:
  static std::size_t index(Host host) { return static_cast<std::size_t>(host); }

  std::array<Listener*, kHostCount> pending_{};
};

struct Kept {
  std::uint64_t at_ms = 0;
  std::string method;
  std::string path;
  std::optional<int> status;
  core::UpstreamFailure failure = core::UpstreamFailure::kNone;
  std::uint64_t duration_ms = 0;

  bool operator==(const Kept&) const = default;
};

void PrintTo(const Kept& kept, std::ostream* out) {
  *out << kept.at_ms << " " << kept.method << " " << kept.path << " "
       << (kept.status ? std::to_string(*kept.status) : "null") << " "
       << core::to_string(kept.failure) << " " << kept.duration_ms;
}

std::vector<Kept> kept(const core::UpstreamOutcomes& outcomes) {
  std::vector<Kept> entries;
  outcomes.for_each([&entries](const core::UpstreamOutcome& outcome) {
    entries.push_back({outcome.at_ms, std::string(outcome.method.view()),
                       std::string(outcome.path.view()),
                       outcome.failure == core::UpstreamFailure::kNone
                           ? std::optional<int>(outcome.status)
                           : std::nullopt,
                       outcome.failure, outcome.duration_ms});
  });
  return entries;
}

// Notes each callback, and how many outcomes were recorded when it came.
class NotingListener final : public UpstreamSender::Listener {
 public:
  explicit NotingListener(const core::UpstreamOutcomes& outcomes) : outcomes_(outcomes) {}

  void on_response(const mg_http_message& response) override {
    calls.push_back("response " + std::to_string(mg_http_status(&response)));
    recorded_at_call.push_back(outcomes_.size());
  }
  void on_failure(Failure failure) override {
    calls.push_back(failure == Failure::kTimeout ? "timeout" : "connection lost");
    recorded_at_call.push_back(outcomes_.size());
  }

  std::vector<std::string> calls;
  std::vector<std::size_t> recorded_at_call;

 private:
  const core::UpstreamOutcomes& outcomes_;
};

class RecordingSenderTest : public ::testing::Test {
 protected:
  SendResult send(Host host, std::string_view method, std::string_view target,
                  NotingListener& listener, std::uint64_t now_ms) {
    clock_.set(now_ms);
    return recorder_.send(host, method, target, "Authorization: Bearer marker\r\n", "body",
                          listener);
  }

  tests::FakeClock clock_;
  TwoHostSender inner_;
  core::UpstreamOutcomes outcomes_;
  RecordingSender recorder_{inner_, outcomes_, clock_};
  NotingListener first_{outcomes_};
  NotingListener second_{outcomes_};
};

TEST_F(RecordingSenderTest, AnAnsweredRequestIsRecordedWithoutItsQueryBeforeItsListenerHears) {
  ASSERT_EQ(send(Host::kApi, "GET", "/v1/me/player?market=from_token&additional_types=track",
                 first_, 1200),
            SendResult::kAccepted);
  EXPECT_EQ(inner_.last_request,
            "GET /v1/me/player?market=from_token&additional_types=track "
            "Authorization: Bearer marker\r\nbody")
      << "the request goes on unchanged";
  EXPECT_EQ(outcomes_.size(), 0U) << "nothing is recorded before the callback";

  clock_.set(1300);
  inner_.respond(Host::kApi, 200);
  EXPECT_EQ(kept(outcomes_), (std::vector<Kept>{{1300, "GET", "/v1/me/player", 200,
                                                 core::UpstreamFailure::kNone, 100}}));
  EXPECT_EQ(first_.calls, (std::vector<std::string>{"response 200"}));
  EXPECT_EQ(first_.recorded_at_call, (std::vector<std::size_t>{1}));
}

TEST_F(RecordingSenderTest, AFailedRequestHasNoStatusAndARefusalOnlyCountsWithoutAConnection) {
  ASSERT_EQ(send(Host::kApi, "GET", "/v1/me/player/devices", first_, 1300),
            SendResult::kAccepted);
  clock_.set(11300);
  inner_.fail(Host::kApi, Failure::kTimeout);

  ASSERT_EQ(send(Host::kApi, "PUT", "/v1/me/player/volume?volume_percent=30", first_, 12000),
            SendResult::kAccepted);
  clock_.set(12250);
  inner_.fail(Host::kApi, Failure::kConnectionLost);

  inner_.result = SendResult::kNoConnection;
  EXPECT_EQ(send(Host::kAccounts, "POST", "/api/token", second_, 13000),
            SendResult::kNoConnection);
  for (const SendResult refusal : {SendResult::kBusy, SendResult::kNotTrusted}) {
    inner_.result = refusal;
    EXPECT_EQ(send(Host::kApi, "GET", "/v1/me/player", second_, 14000), refusal);
  }

  EXPECT_EQ(kept(outcomes_),
            (std::vector<Kept>{
                {11300, "GET", "/v1/me/player/devices", std::nullopt,
                 core::UpstreamFailure::kTimeout, 10000},
                {12250, "PUT", "/v1/me/player/volume", std::nullopt,
                 core::UpstreamFailure::kConnection, 250},
                {13000, "POST", "/api/token", std::nullopt, core::UpstreamFailure::kConnection, 0},
            }));
  EXPECT_EQ(first_.calls, (std::vector<std::string>{"timeout", "connection lost"}));
  EXPECT_EQ(first_.recorded_at_call, (std::vector<std::size_t>{1, 2}));
  EXPECT_TRUE(second_.calls.empty()) << "a refusal never calls the listener";
}

TEST_F(RecordingSenderTest, TwoHostsInFlightAtOnceEachReachTheirOwnListener) {
  ASSERT_EQ(send(Host::kAccounts, "POST", "/api/token", first_, 0), SendResult::kAccepted);
  ASSERT_EQ(send(Host::kApi, "GET", "/v1/me/player/devices", second_, 10), SendResult::kAccepted);

  clock_.set(60);
  inner_.respond(Host::kApi, 429);
  EXPECT_TRUE(first_.calls.empty());
  EXPECT_EQ(second_.calls, (std::vector<std::string>{"response 429"}));

  clock_.set(90);
  inner_.respond(Host::kAccounts, 200);
  EXPECT_EQ(first_.calls, (std::vector<std::string>{"response 200"}));
  EXPECT_EQ(second_.calls, (std::vector<std::string>{"response 429"}));
  EXPECT_EQ(kept(outcomes_),
            (std::vector<Kept>{
                {60, "GET", "/v1/me/player/devices", 429, core::UpstreamFailure::kNone, 50},
                {90, "POST", "/api/token", 200, core::UpstreamFailure::kNone, 90},
            }));
}

TEST_F(RecordingSenderTest, ASecondRequestToABusyHostIsRefusedAndRecordsNothing) {
  ASSERT_EQ(send(Host::kApi, "GET", "/v1/me/player", first_, 0), SendResult::kAccepted);
  EXPECT_EQ(send(Host::kApi, "POST", "/v1/me/player/next", second_, 5), SendResult::kBusy);
  EXPECT_EQ(inner_.sends, 1) << "the inner sender never saw it";
  clock_.set(40);
  inner_.respond(Host::kApi, 200);
  EXPECT_EQ(kept(outcomes_), (std::vector<Kept>{{40, "GET", "/v1/me/player", 200,
                                                 core::UpstreamFailure::kNone, 40}}));
  EXPECT_EQ(first_.calls, (std::vector<std::string>{"response 200"}));
  EXPECT_TRUE(second_.calls.empty());
}

}  // namespace
}  // namespace picoloco::adapters::spotify
