#include "core/upstream_outcomes.hpp"

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

struct Kept {
  std::uint64_t at_ms = 0;
  std::string method;
  std::string path;
  int status = 0;
  UpstreamFailure failure = UpstreamFailure::kNone;
  std::uint64_t duration_ms = 0;

  bool operator==(const Kept&) const = default;
};

void PrintTo(const Kept& kept, std::ostream* out) {
  *out << kept.at_ms << " " << kept.method << " " << kept.path << " " << kept.status << " "
       << to_string(kept.failure) << " " << kept.duration_ms;
}

// What the outcomes hold, oldest first.
std::vector<Kept> kept(const UpstreamOutcomes& outcomes) {
  std::vector<Kept> entries;
  outcomes.for_each([&entries](const UpstreamOutcome& outcome) {
    entries.push_back({outcome.at_ms, std::string(outcome.method.view()),
                       std::string(outcome.path.view()), outcome.status, outcome.failure,
                       outcome.duration_ms});
  });
  return entries;
}

TEST(UpstreamOutcomesTest, RecordsEachRequestWithoutItsQueryOldestFirst) {
  UpstreamOutcomes outcomes;
  EXPECT_EQ(outcomes.size(), 0U);
  outcomes.record(0, "POST", "/api/token", 200, UpstreamFailure::kNone, 120);
  outcomes.record(1100, "GET", "/v1/me/player/devices", 200, UpstreamFailure::kNone, 100);
  outcomes.record(1200, "GET", "/v1/me/player?market=from_token&additional_types=track", 200,
                  UpstreamFailure::kNone, 100);
  outcomes.record(1500, "PUT", "/v1/me/player/volume?volume_percent=30", 204,
                  UpstreamFailure::kNone, 80);
  EXPECT_EQ(outcomes.size(), 4U);
  EXPECT_EQ(kept(outcomes),
            (std::vector<Kept>{{0, "POST", "/api/token", 200, UpstreamFailure::kNone, 120},
                               {1100, "GET", "/v1/me/player/devices", 200, UpstreamFailure::kNone,
                                100},
                               {1200, "GET", "/v1/me/player", 200, UpstreamFailure::kNone, 100},
                               {1500, "PUT", "/v1/me/player/volume", 204, UpstreamFailure::kNone,
                                80}}));
}

TEST(UpstreamOutcomesTest, AFailureHasNoStatus) {
  UpstreamOutcomes outcomes;
  outcomes.record(11300, "GET", "/v1/me/player/devices", 200, UpstreamFailure::kTimeout, 10000);
  outcomes.record(11400, "POST", "/v1/me/player/next", 0, UpstreamFailure::kConnection, 0);
  EXPECT_EQ(kept(outcomes),
            (std::vector<Kept>{
                {11300, "GET", "/v1/me/player/devices", 0, UpstreamFailure::kTimeout, 10000},
                {11400, "POST", "/v1/me/player/next", 0, UpstreamFailure::kConnection, 0}}));
}

TEST(UpstreamOutcomesTest, KeepsTheNewest20) {
  UpstreamOutcomes outcomes;
  for (std::uint64_t i = 0; i < 21; ++i) {
    outcomes.record(i, "GET", "/v1/me/player/" + std::to_string(i), 200, UpstreamFailure::kNone,
                    i);
  }
  const std::vector<Kept> entries = kept(outcomes);
  ASSERT_EQ(entries.size(), 20U);
  EXPECT_EQ(outcomes.size(), 20U);
  for (std::size_t k = 0; k < entries.size(); ++k) {
    EXPECT_EQ(entries[k].at_ms, k + 1);
    EXPECT_EQ(entries[k].path, "/v1/me/player/" + std::to_string(k + 1));
  }

  // And on: each new one drops the oldest.
  for (std::uint64_t i = 21; i < 45; ++i) {
    outcomes.record(i, "GET", "/", 200, UpstreamFailure::kNone, 0);
  }
  ASSERT_EQ(outcomes.size(), 20U);
  EXPECT_EQ(kept(outcomes).front().at_ms, 25U);
  EXPECT_EQ(kept(outcomes).back().at_ms, 44U);
}

TEST(UpstreamOutcomesTest, ThePathIsTheTargetBeforeItsFirstQuestionMarkCutTo32Bytes) {
  const std::string long_path = "/" + std::string(40, 'p');
  // "€" is 3 bytes in UTF-8; here a cut at 32 bytes would split it.
  const std::string euro_path = "/" + std::string(29, 'e') + "\xE2\x82\xAC";
  UpstreamOutcomes outcomes;
  for (const std::string& target :
       {std::string("/v1/me/player?a=1?b=2"), std::string("?market=from_token"), long_path,
        long_path + "?q=1", std::string("/v1?") + std::string(40, 'q'), euro_path}) {
    outcomes.record(0, "GET", target, 200, UpstreamFailure::kNone, 0);
  }
  std::vector<std::string> paths;
  for (const Kept& entry : kept(outcomes)) {
    paths.push_back(entry.path);
  }
  EXPECT_EQ(paths, (std::vector<std::string>{"/v1/me/player", "", long_path.substr(0, 32),
                                             long_path.substr(0, 32), "/v1",
                                             "/" + std::string(29, 'e')}));
}

TEST(UpstreamOutcomesTest, TheMethodIsCutTo7Bytes) {
  UpstreamOutcomes outcomes;
  outcomes.record(0, "OPTIONS", "/", 200, UpstreamFailure::kNone, 0);
  outcomes.record(0, "PROPFIND", "/", 200, UpstreamFailure::kNone, 0);
  EXPECT_EQ(kept(outcomes)[0].method, "OPTIONS");
  EXPECT_EQ(kept(outcomes)[1].method, "PROPFIN");
}

}  // namespace
}  // namespace picoloco::core
