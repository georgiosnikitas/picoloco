#include "core/poller.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/status.hpp"

namespace picoloco::core {
namespace {

using Kind = PlayerReply::Kind;
using Track = PlaybackModel::Track;
using Device = PlaybackModel::Device;
using Volume = PlaybackModel::Volume;

constexpr std::uint64_t kDelayMs = 2500;
constexpr std::uint64_t kMinuteMs = 60000;

class PollerTest : public ::testing::Test {
 protected:
  PollerTest() { playing(); }

  // reply_ as a playing track on an active device with volume support.
  void playing() {
    reply_.clear();
    reply_.kind = Kind::kPlayback;
    reply_.is_playing = true;
    reply_.progress_ms = 168000;
    Track& track = reply_.track.emplace();
    ASSERT_TRUE(track.title.assign("Placeholder Title"));
    ASSERT_TRUE(track.artist.assign("Artist One, Artist Two"));
    ASSERT_TRUE(track.cover_url.assign("https://i.scdn.co/image/placeholder-300"));
    track.duration_ms = 713000;
    Device& device = reply_.device.emplace();
    ASSERT_TRUE(device.id.assign("device-id-1"));
    ASSERT_TRUE(device.name.assign("Placeholder Speaker"));
    ASSERT_TRUE(device.type.assign("Speaker"));
    device.active = true;
    device.supports_volume = true;
    reply_.volume_percent = 40;
  }

  void of_kind(Kind kind) {
    reply_.clear();
    reply_.kind = kind;
  }

  // One poll: due, sent and answered with reply_ at `now_ms`.
  void poll(std::uint64_t now_ms, std::uint32_t random = 0) {
    ASSERT_TRUE(poller_.poll_due(now_ms)) << now_ms;
    poller_.poll_sent(now_ms);
    EXPECT_TRUE(poller_.in_flight());
    EXPECT_FALSE(poller_.poll_due(now_ms));
    poller_.poll_finished(reply_, now_ms, random);
    EXPECT_FALSE(poller_.in_flight());
  }

  // A read at `now_ms` and one poll answered with reply_ then.
  void read_and_poll(std::uint64_t now_ms) {
    poller_.state_read(now_ms);
    poll(now_ms);
  }

  // The first time at or after `from_ms`, up to `to_ms`, that a poll is due,
  // reading the state at each step so readers never pause it.
  std::optional<std::uint64_t> next_due(std::uint64_t from_ms, std::uint64_t to_ms) {
    for (std::uint64_t now_ms = from_ms; now_ms <= to_ms; ++now_ms) {
      if (poller_.poll_due(now_ms)) {
        return now_ms;
      }
    }
    return std::nullopt;
  }

  void expect_nothing_playing() {
    EXPECT_FALSE(model_.track());
    EXPECT_EQ(model_.progress_ms(), 0U);
    EXPECT_TRUE(model_.active_device_id().empty());
    EXPECT_TRUE(model_.devices().empty());
    EXPECT_EQ(model_.volume(), Volume{});
  }

  PlaybackModel model_;
  Poller poller_{model_, Status::kStarting};
  PlayerReply reply_;
};

TEST_F(PollerTest, StartsWithTheBootStatusAndNoPollBeforeTheFirstRead) {
  EXPECT_EQ(model_.status(), Status::kStarting);
  EXPECT_EQ(model_.seq(), 0U);
  EXPECT_FALSE(model_.last_success_ms());
  EXPECT_EQ(model_.retry_after_s(), 0U);
  expect_nothing_playing();
  for (const std::uint64_t now_ms :
       {std::uint64_t{0}, std::uint64_t{2500}, std::uint64_t{24 * 3600 * 1000ULL}}) {
    EXPECT_FALSE(poller_.poll_due(now_ms));
  }
}

TEST_F(PollerTest, TheFirstReadMakesAPollDueAtOnce) {
  poller_.state_read(90000);
  EXPECT_TRUE(poller_.poll_due(90000));
  EXPECT_EQ(model_.status(), Status::kStarting);  // A read changes nothing.
  EXPECT_EQ(model_.seq(), 0U);
}

TEST_F(PollerTest, PlayingTrackFillsTheModel) {
  read_and_poll(1000);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title, std::string_view("Placeholder Title"));
  EXPECT_EQ(model_.track()->artist, std::string_view("Artist One, Artist Two"));
  EXPECT_EQ(model_.track()->cover_url, std::string_view("https://i.scdn.co/image/placeholder-300"));
  EXPECT_EQ(model_.track()->duration_ms, 713000U);
  EXPECT_EQ(model_.progress_ms(), 168000U);
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_EQ(model_.devices()[0], *reply_.device);
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-id-1"));
  EXPECT_EQ(model_.volume(), (Volume{true, 40}));
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  EXPECT_EQ(model_.seq(), 1U);
}

TEST_F(PollerTest, PausedTrackIsPaused) {
  reply_.is_playing = false;
  read_and_poll(1000);
  EXPECT_EQ(model_.status(), Status::kPaused);
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.progress_ms(), 168000U);
}

TEST_F(PollerTest, ProgressIsClampedToTheDuration) {
  reply_.progress_ms = 900000;
  read_and_poll(1000);
  EXPECT_EQ(model_.progress_ms(), 713000U);
}

TEST_F(PollerTest, SeqGoesUpByOneOnlyWhenAStoredFieldChanges) {
  read_and_poll(1000);
  ASSERT_EQ(model_.seq(), 1U);

  // The same reply changes nothing but the success time.
  poll(3500);
  EXPECT_EQ(model_.seq(), 1U);
  EXPECT_EQ(model_.last_success_ms(), 3500U);

  // Several changes in one reply count once.
  reply_.progress_ms = 170500;
  reply_.volume_percent = 41;
  ASSERT_TRUE(reply_.track->title.assign("Another Title"));
  poll(6000);
  EXPECT_EQ(model_.seq(), 2U);

  reply_.device->name.clear();
  poll(8500);
  EXPECT_EQ(model_.seq(), 3U);
  EXPECT_EQ(model_.devices()[0].name, std::string_view(""));
}

TEST_F(PollerTest, NoPlaybackIsIdleAndClearsEverything) {
  read_and_poll(1000);
  of_kind(Kind::kNoPlayback);
  poll(3500);
  EXPECT_EQ(model_.status(), Status::kIdle);
  expect_nothing_playing();
  EXPECT_EQ(model_.last_success_ms(), 3500U);
  EXPECT_EQ(model_.seq(), 2U);
}

TEST_F(PollerTest, NothingLoadedIsIdleAndKeepsTheReportedDevice) {
  reply_.is_playing = false;
  reply_.track.reset();
  reply_.progress_ms = 5000;
  read_and_poll(1000);
  EXPECT_EQ(model_.status(), Status::kIdle);
  EXPECT_FALSE(model_.track());
  EXPECT_EQ(model_.progress_ms(), 0U);
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_EQ(model_.devices()[0].name, std::string_view("Placeholder Speaker"));
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-id-1"));
  EXPECT_EQ(model_.volume(), (Volume{true, 40}));
}

TEST_F(PollerTest, UnsupportedItemIsPlayingWithoutATrack) {
  read_and_poll(1000);
  reply_.track.reset();  // An episode, which the adapter does not turn into a track.
  reply_.progress_ms = 5000;
  poll(3500);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_FALSE(model_.track());
  EXPECT_EQ(model_.progress_ms(), 0U);
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-id-1"));
}

TEST_F(PollerTest, OnlyAnActiveDeviceWithAnIdIsTheActiveDevice) {
  reply_.device->active = false;
  read_and_poll(1000);
  EXPECT_TRUE(model_.active_device_id().empty());
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_FALSE(model_.devices()[0].active);

  reply_.device->active = true;
  reply_.device->id.clear();  // A null or over-long ID.
  poll(3500);
  EXPECT_TRUE(model_.active_device_id().empty());
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_TRUE(model_.devices()[0].active);
}

TEST_F(PollerTest, VolumeIsTheDevicesSupportAndItsPercentOrNone) {
  reply_.device->supports_volume = false;
  read_and_poll(1000);
  EXPECT_EQ(model_.volume(), (Volume{false, 40}));

  reply_.device->supports_volume = true;
  reply_.volume_percent.reset();
  poll(3500);
  EXPECT_EQ(model_.volume(), (Volume{true, std::nullopt}));

  reply_.device.reset();
  reply_.volume_percent = 40;
  poll(6000);
  EXPECT_EQ(model_.volume(), Volume{});
  EXPECT_TRUE(model_.devices().empty());
  EXPECT_TRUE(model_.active_device_id().empty());
}

TEST_F(PollerTest, NextPollIsDue2500MsAfterThePreviousSettles) {
  poller_.state_read(1000);
  ASSERT_TRUE(poller_.poll_due(1000));
  poller_.poll_sent(1000);
  // In flight: never a second poll, however long it takes.
  for (const std::uint64_t now_ms :
       {std::uint64_t{1001}, std::uint64_t{3500}, std::uint64_t{9000}}) {
    poller_.state_read(now_ms);
    EXPECT_FALSE(poller_.poll_due(now_ms)) << now_ms;
  }
  poller_.poll_finished(reply_, 9000, 0);
  EXPECT_EQ(next_due(9000, 20000), 9000 + kDelayMs);
}

TEST_F(PollerTest, FailuresWaitTheLongerOf2500MsAndTheBackoff) {
  poller_.state_read(0);
  std::uint64_t now_ms = 0;
  // With no jitter, the n-th Backoff delay is 1, 1, 2, 4, 8 and 16 s.
  for (const std::uint64_t wait_ms : {kDelayMs, kDelayMs, kDelayMs, std::uint64_t{4000},
                                      std::uint64_t{8000}, std::uint64_t{16000}}) {
    poller_.state_read(now_ms);
    ASSERT_TRUE(poller_.poll_due(now_ms));
    poller_.poll_sent(now_ms);
    poller_.poll_failed(now_ms, 0);
    EXPECT_FALSE(poller_.in_flight());
    poller_.state_read(now_ms + wait_ms - 1);
    EXPECT_FALSE(poller_.poll_due(now_ms + wait_ms - 1));
    EXPECT_TRUE(poller_.poll_due(now_ms + wait_ms));
    now_ms += wait_ms;
  }

  // A success resets the Backoff: the next failure waits 2.5 s again.
  poll(now_ms);
  now_ms += kDelayMs;
  poller_.state_read(now_ms);
  of_kind(Kind::kFailed);
  poll(now_ms);
  EXPECT_FALSE(poller_.poll_due(now_ms + kDelayMs - 1));
  EXPECT_TRUE(poller_.poll_due(now_ms + kDelayMs));
}

TEST_F(PollerTest, FailedReplyLeavesTheModelAndCountsAsAFailure) {
  read_and_poll(1000);
  const std::uint32_t seq = model_.seq();
  of_kind(Kind::kFailed);
  std::uint64_t now_ms = 1000 + kDelayMs;
  // The fourth failure waits the 4 s Backoff delay, not 2.5 s.
  for (const std::uint64_t wait_ms : {kDelayMs, kDelayMs, kDelayMs, std::uint64_t{4000}}) {
    poller_.state_read(now_ms);
    poll(now_ms);
    EXPECT_EQ(next_due(now_ms, now_ms + 20000), now_ms + wait_ms);
    now_ms += wait_ms;
  }

  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.seq(), seq);
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title, std::string_view("Placeholder Title"));
  EXPECT_EQ(model_.last_success_ms(), 1000U);
}

TEST_F(PollerTest, StatusStaysStartingUntilTheFirstSuccess) {
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_failed(0, 0);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 3;
  poller_.state_read(2500);
  poll(2500);
  of_kind(Kind::kFailed);
  poller_.state_read(5500);
  poll(5500);
  EXPECT_EQ(model_.status(), Status::kStarting);
  EXPECT_EQ(model_.seq(), 0U);
  EXPECT_FALSE(model_.last_success_ms());

  playing();
  poller_.state_read(8000);
  poll(8000);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.last_success_ms(), 8000U);
}

TEST_F(PollerTest, RateLimitWaitsTheClampedRetryAfterAndLeavesTheModel) {
  read_and_poll(1000);
  const std::uint32_t seq = model_.seq();
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 10;
  poller_.state_read(3500);
  poll(3500);
  EXPECT_EQ(poller_.retry_after_s(), 10U);
  EXPECT_EQ(next_due(3500, 20000), 13500U);
  EXPECT_EQ(model_.seq(), seq);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  EXPECT_EQ(model_.retry_after_s(), 0U);

  // Short waits still wait 2.5 s; 0 counts as 1 s.
  reply_.retry_after_s = 0;
  poll(13500);
  EXPECT_EQ(poller_.retry_after_s(), 1U);
  EXPECT_EQ(next_due(13500, 20000), 13500 + kDelayMs);

  // Long waits stop at a day.
  reply_.retry_after_s = 999999999;
  poll(16000);
  EXPECT_EQ(poller_.retry_after_s(), 86400U);
  poller_.state_read(16000 + 86400000 - 1);
  EXPECT_FALSE(poller_.poll_due(16000 + 86400000 - 1));
  EXPECT_TRUE(poller_.poll_due(16000 + 86400000));
}

TEST_F(PollerTest, RateLimitLeavesTheBackoffAlone) {
  poller_.state_read(0);
  of_kind(Kind::kFailed);
  poll(0);     // Backoff 1 s: waits 2.5 s.
  poll(2500);  // Backoff 1 s: waits 2.5 s.
  poll(5000);  // Backoff 2 s: waits 2.5 s.
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 1;
  poller_.state_read(7500);
  poll(7500);
  // The fourth failure waits the 4 s Backoff delay.
  of_kind(Kind::kFailed);
  poller_.state_read(10000);
  poll(10000);
  EXPECT_EQ(next_due(10000, 20000), 14000U);
}

TEST_F(PollerTest, PollingPausesAMinuteAfterTheLastRead) {
  read_and_poll(1000);
  EXPECT_TRUE(poller_.poll_due(1000 + kMinuteMs - 1));
  EXPECT_FALSE(poller_.poll_due(1000 + kMinuteMs));
  EXPECT_FALSE(poller_.poll_due(1000 + 10 * kMinuteMs));

  // The next read makes a poll due at once.
  poller_.state_read(1000 + 10 * kMinuteMs);
  EXPECT_TRUE(poller_.poll_due(1000 + 10 * kMinuteMs));
}

TEST_F(PollerTest, AReadAfterAPauseStillWaitsForAPendingRetryAfter) {
  poller_.state_read(1000);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 120;
  poll(1000);
  // No reads for over a minute, then one before the wait is over.
  poller_.state_read(100000);
  EXPECT_FALSE(poller_.poll_due(100000));
  EXPECT_FALSE(poller_.poll_due(120999));
  EXPECT_TRUE(poller_.poll_due(121000));
}

TEST_F(PollerTest, AReadAfterAPauseStillWaitsForAPendingBackoff) {
  of_kind(Kind::kFailed);
  std::uint64_t now_ms = 0;
  for (const std::uint64_t wait_ms : {kDelayMs, kDelayMs, kDelayMs, std::uint64_t{4000},
                                      std::uint64_t{8000}, std::uint64_t{16000}}) {
    poller_.state_read(now_ms);
    poll(now_ms);
    now_ms += wait_ms;
  }
  // The seventh failure, at 35.5 s and with the most jitter, waits the 60 s
  // cap. The last read was at 19.5 s, so polling pauses at 79.5 s.
  ASSERT_EQ(now_ms, 35500U);
  poll(now_ms, 30000);
  EXPECT_FALSE(poller_.poll_due(79500));

  poller_.state_read(85000);
  EXPECT_FALSE(poller_.poll_due(85000));
  EXPECT_FALSE(poller_.poll_due(95499));
  EXPECT_TRUE(poller_.poll_due(95500));
}

TEST_F(PollerTest, UnprovisionedNeverPolls) {
  PlaybackModel model;
  Poller poller(model, Status::kUnprovisioned);
  EXPECT_EQ(model.status(), Status::kUnprovisioned);
  poller.state_read(0);
  EXPECT_FALSE(poller.poll_due(0));
  EXPECT_FALSE(poller.poll_due(kMinuteMs - 1));
}

TEST_F(PollerTest, AuthorizationExpiredClearsPlaybackAndStopsPolling) {
  read_and_poll(1000);
  const std::uint32_t seq = model_.seq();
  poller_.authorization_expired();
  EXPECT_EQ(model_.status(), Status::kAuthExpired);
  expect_nothing_playing();
  EXPECT_EQ(model_.seq(), seq + 1);
  for (const std::uint64_t now_ms : {std::uint64_t{3500}, std::uint64_t{30000}}) {
    poller_.state_read(now_ms);
    EXPECT_FALSE(poller_.poll_due(now_ms));
  }

  // Latched: a reply cannot bring playback back, and expiring again changes
  // nothing.
  poller_.poll_finished(reply_, 30000, 0);
  EXPECT_EQ(model_.status(), Status::kAuthExpired);
  expect_nothing_playing();
  poller_.authorization_expired();
  EXPECT_EQ(model_.seq(), seq + 1);
}

TEST_F(PollerTest, OnlySuccessesSetTheSuccessTime) {
  read_and_poll(1000);
  of_kind(Kind::kFailed);
  poller_.state_read(3500);
  poll(3500);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 1;
  poller_.state_read(6000);
  poll(6000);
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  of_kind(Kind::kNoPlayback);
  poller_.state_read(8500);
  poll(8500);
  EXPECT_EQ(model_.last_success_ms(), 8500U);
}

TEST_F(PollerTest, PollNowMakesThePollDueAtOnceAfterASettledPoll) {
  read_and_poll(1000);
  EXPECT_FALSE(poller_.poll_due(1100));
  poller_.poll_now(1100);
  EXPECT_TRUE(poller_.poll_due(1100));
  poll(1100);
  EXPECT_EQ(next_due(1100, 10000), 1100 + kDelayMs) << "the cadence resumes from there";

  // It also cuts a Backoff wait short.
  of_kind(Kind::kFailed);
  for (const std::uint64_t now_ms : {std::uint64_t{3600}, std::uint64_t{6100},
                                     std::uint64_t{8600}, std::uint64_t{11100}}) {
    poller_.state_read(now_ms);
    poll(now_ms);
  }
  EXPECT_FALSE(poller_.poll_due(11200)) << "the fourth failure waits 4 s";
  poller_.poll_now(11200);
  EXPECT_TRUE(poller_.poll_due(11200));
}

TEST_F(PollerTest, PollNowNeverGoesBeforeAPendingRetryAfter) {
  poller_.state_read(1000);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 10;
  poll(1000);
  poller_.poll_now(2000);
  EXPECT_FALSE(poller_.poll_due(2000));
  EXPECT_FALSE(poller_.poll_due(10999));
  EXPECT_TRUE(poller_.poll_due(11000));

  // A Retry-After under 2.5 s holds it back only until the wait ends.
  reply_.retry_after_s = 1;
  poll(11000);
  poller_.poll_now(11200);
  EXPECT_FALSE(poller_.poll_due(11999));
  EXPECT_TRUE(poller_.poll_due(12000));
}

TEST_F(PollerTest, APollInFlightAbsorbsPollNow) {
  poller_.state_read(1000);
  poller_.poll_sent(1000);
  poller_.poll_now(1100);
  EXPECT_FALSE(poller_.poll_due(1100));
  poller_.poll_finished(reply_, 1200, 0);
  EXPECT_EQ(next_due(1200, 10000), 1200 + kDelayMs);
}

TEST_F(PollerTest, PollNowKeepsTheReaderWindowAndTheBlockedStatuses) {
  poller_.poll_now(0);
  EXPECT_FALSE(poller_.poll_due(0)) << "no read yet";

  read_and_poll(1000);
  poller_.poll_now(1000 + kMinuteMs);
  EXPECT_FALSE(poller_.poll_due(1000 + kMinuteMs)) << "no read in the last minute";

  poller_.state_read(70000);
  poller_.authorization_expired();
  poller_.poll_now(70000);
  EXPECT_FALSE(poller_.poll_due(70000));

  PlaybackModel model;
  Poller unprovisioned(model, Status::kUnprovisioned);
  unprovisioned.state_read(0);
  unprovisioned.poll_now(0);
  EXPECT_FALSE(unprovisioned.poll_due(0));
}

}  // namespace
}  // namespace picoloco::core
