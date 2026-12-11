#include "core/poller.hpp"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "core/devices_reply.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/status.hpp"

namespace picoloco::core {
namespace {

using Kind = PlayerReply::Kind;
using Track = PlaybackModel::Track;
using Device = PlaybackModel::Device;
using Volume = PlaybackModel::Volume;
using Due = Poller::Due;

constexpr std::uint64_t kDelayMs = 2500;
constexpr std::uint64_t kDevicesDelayMs = 10000;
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

  // devices_ as a device poll that lists `ids`, in order. Each is a computer
  // named after its ID, so it differs from reply_'s device.
  void listing(const std::vector<std::string>& ids) {
    devices_.clear();
    devices_.kind = DevicesReply::Kind::kDevices;
    for (const std::string& id : ids) {
      Device& device = devices_.devices[devices_.count++];
      ASSERT_TRUE(device.id.assign(id));
      ASSERT_TRUE(device.name.assign("Listed " + id));
      ASSERT_TRUE(device.type.assign("Computer"));
    }
  }

  // "device-00" to "device-<n - 1>".
  static std::vector<std::string> numbered(std::size_t n) {
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < n; ++i) {
      ids.push_back((i < 10 ? "device-0" : "device-") + std::to_string(i));
    }
    return ids;
  }

  // One device poll: due, sent and answered with devices_ at `now_ms`.
  void poll_devices(std::uint64_t now_ms, std::uint32_t random = 0) {
    ASSERT_TRUE(poller_.devices_due(now_ms)) << now_ms;
    poller_.devices_sent(now_ms);
    EXPECT_TRUE(poller_.devices_in_flight());
    EXPECT_FALSE(poller_.devices_due(now_ms));
    poller_.devices_finished(devices_, now_ms, random);
    EXPECT_FALSE(poller_.devices_in_flight());
  }

  // A read at `now_ms` and one device poll answered with devices_ then.
  void read_and_poll_devices(std::uint64_t now_ms) {
    poller_.state_read(now_ms);
    poll_devices(now_ms);
  }

  // The first time at or after `from_ms`, up to `to_ms`, that a device poll
  // is due.
  std::optional<std::uint64_t> devices_next_due(std::uint64_t from_ms, std::uint64_t to_ms) {
    for (std::uint64_t now_ms = from_ms; now_ms <= to_ms; ++now_ms) {
      if (poller_.devices_due(now_ms)) {
        return now_ms;
      }
    }
    return std::nullopt;
  }

  // The model's device IDs in order, the active one marked with "*".
  std::vector<std::string> listed() const {
    std::vector<std::string> ids;
    for (const Device& device : model_.devices()) {
      ids.push_back(std::string(device.id.view()) + (device.active ? "*" : ""));
    }
    return ids;
  }

  PlaybackModel model_;
  Poller poller_{model_, Status::kStarting};
  PlayerReply reply_;
  DevicesReply devices_;
};

TEST_F(PollerTest, StartsWithTheBootStatusAndNoPollBeforeTheFirstRead) {
  EXPECT_EQ(model_.status(), Status::kStarting);
  EXPECT_EQ(model_.seq(), 0U);
  EXPECT_FALSE(model_.last_success_ms());
  EXPECT_EQ(model_.retry_after_s(0), 0U);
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
  // Without an active device nothing plays: no_active_device, with no track,
  // no progress and no volume, and the device still listed as inactive.
  reply_.device->active = false;
  read_and_poll(1000);
  EXPECT_EQ(model_.status(), Status::kNoActiveDevice);
  EXPECT_FALSE(model_.track());
  EXPECT_EQ(model_.progress_ms(), 0U);
  EXPECT_EQ(model_.volume(), Volume{});
  EXPECT_TRUE(model_.active_device_id().empty());
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_FALSE(model_.devices()[0].active);
  EXPECT_EQ(model_.devices()[0].name, std::string_view("Placeholder Speaker"));
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  EXPECT_EQ(model_.seq(), 1U);

  // An active device without an ID still plays, but cannot be named.
  reply_.device->active = true;
  reply_.device->id.clear();  // A null or over-long ID.
  poll(3500);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_TRUE(model_.active_device_id().empty());
  ASSERT_EQ(model_.devices().size(), 1U);
  EXPECT_TRUE(model_.devices()[0].active);
  EXPECT_EQ(model_.volume(), (Volume{true, 40}));
  EXPECT_EQ(model_.seq(), 2U);
}

TEST_F(PollerTest, PlaybackWithoutAnyDeviceIsNoActiveDeviceAndA204IsIdle) {
  reply_.device.reset();
  read_and_poll(1000);
  EXPECT_EQ(model_.status(), Status::kNoActiveDevice);
  expect_nothing_playing();

  of_kind(Kind::kNoPlayback);
  poll(3500);
  EXPECT_EQ(model_.status(), Status::kIdle);
  expect_nothing_playing();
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

TEST_F(PollerTest, StatusStaysStartingUntilTheFirstSuccessUnlessAWaitOrAnOutageApplies) {
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_failed(0, 0);
  EXPECT_EQ(model_.status(), Status::kStarting) << "a failure alone reports no outage";

  // A 429 shows rate_limited, and the wait's end starting again.
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 3;
  poller_.state_read(2500);
  poll(2500);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_EQ(model_.seq(), 1U);
  poller_.tick(5499);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  poller_.tick(5500);
  EXPECT_EQ(model_.status(), Status::kStarting);
  EXPECT_EQ(model_.seq(), 2U);

  // An outage before the first success replaces starting.
  of_kind(Kind::kFailed);
  poller_.state_read(5500);
  poll(5500);
  poller_.upstream_failed(Poller::Outage::kOffline, 5500);
  EXPECT_EQ(model_.status(), Status::kOffline);
  EXPECT_EQ(model_.seq(), 3U);
  EXPECT_FALSE(model_.last_success_ms());

  playing();
  poller_.state_read(8000);
  poll(8000);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.seq(), 4U);
  EXPECT_EQ(model_.last_success_ms(), 8000U);
}

TEST_F(PollerTest, RateLimitWaitsTheClampedRetryAfterAndShowsRateLimitedUntilItEnds) {
  read_and_poll(1000);
  const std::uint32_t seq = model_.seq();
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 10;
  poller_.state_read(3500);
  poll(3500);
  EXPECT_EQ(poller_.retry_after_s(), 10U);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_EQ(model_.seq(), seq + 1);
  EXPECT_TRUE(poller_.rate_limit_pending(13499));
  EXPECT_FALSE(poller_.rate_limit_pending(13500));
  EXPECT_EQ(next_due(3500, 20000), 13500U);
  // Only the status changed: the track and the success time stay.
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title, std::string_view("Placeholder Title"));
  EXPECT_EQ(model_.progress_ms(), 168000U);
  EXPECT_EQ(model_.last_success_ms(), 1000U);

  // The next pass once the wait has ended brings the playback status back.
  poller_.tick(13499);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  poller_.tick(13500);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.seq(), seq + 2);

  // Short waits still wait 2.5 s; 0 counts as 1 s.
  reply_.retry_after_s = 0;
  poll(13500);
  EXPECT_EQ(poller_.retry_after_s(), 1U);
  EXPECT_FALSE(poller_.rate_limit_pending(14500));
  EXPECT_EQ(next_due(13500, 20000), 13500 + kDelayMs);

  // Long waits stop at a day.
  reply_.retry_after_s = 999999999;
  poll(16000);
  EXPECT_EQ(poller_.retry_after_s(), 86400U);
  EXPECT_EQ(model_.retry_after_s(16000), 86400U);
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
  EXPECT_EQ(poller_.playback_retry().failures, 3U);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 1U) << "it counts as a 429 instead";
  // The fourth failure waits the 4 s Backoff delay.
  of_kind(Kind::kFailed);
  poller_.state_read(10000);
  poll(10000);
  EXPECT_EQ(next_due(10000, 20000), 14000U);
}

// --- Status precedence, outages and the shared rate-limit wait ----------------

TEST_F(PollerTest, AnOutageShowsUntilAUsablePlaybackReplyAndChangesNothingElse) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  poll(1000);
  const std::uint32_t seq = model_.seq();
  poller_.upstream_failed(Poller::Outage::kOffline, 2000);
  EXPECT_EQ(model_.status(), Status::kOffline);
  EXPECT_EQ(model_.seq(), seq + 1);
  // The last failure decides which outage shows.
  poller_.upstream_failed(Poller::Outage::kSpotifyUnavailable, 2100);
  EXPECT_EQ(model_.status(), Status::kSpotifyUnavailable);
  EXPECT_EQ(model_.seq(), seq + 2);
  poller_.upstream_failed(Poller::Outage::kSpotifyUnavailable, 2200);
  EXPECT_EQ(model_.seq(), seq + 2) << "the same outage again changes nothing";
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title, std::string_view("Placeholder Title"));
  EXPECT_EQ(model_.progress_ms(), 168000U);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-id-1*", "device-a"}));
  EXPECT_EQ(model_.last_success_ms(), 1000U);

  // A device poll that succeeds confirms nothing about playback, and a
  // failed playback poll even less.
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000 + kDevicesDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-id-1*", "device-a", "device-b"}));
  EXPECT_EQ(model_.status(), Status::kSpotifyUnavailable);
  of_kind(Kind::kFailed);
  poll(1000 + kDevicesDelayMs);
  EXPECT_EQ(model_.status(), Status::kSpotifyUnavailable);

  // Only a usable playback reply ends it, a 204 too.
  of_kind(Kind::kNoPlayback);
  poller_.state_read(13500);
  poll(13500);
  EXPECT_EQ(model_.status(), Status::kIdle);
  poller_.upstream_failed(Poller::Outage::kOffline, 14000);
  playing();
  poller_.state_read(16000);
  poll(16000);
  EXPECT_EQ(model_.status(), Status::kPlaying);
}

TEST_F(PollerTest, AWaitOutranksAnOutageWhichOutranksThePlaybackStatus) {
  read_and_poll(1000);
  ASSERT_EQ(model_.seq(), 1U);
  poller_.upstream_failed(Poller::Outage::kOffline, 1500);
  ASSERT_EQ(model_.status(), Status::kOffline);
  poller_.rate_limited(8, 3500, 0);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_EQ(model_.seq(), 3U);
  poller_.tick(11499);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  // Once the wait ends, the outage that came before it still stands.
  poller_.tick(11500);
  EXPECT_EQ(model_.status(), Status::kOffline);
  EXPECT_EQ(model_.seq(), 4U);
  poller_.tick(11600);
  EXPECT_EQ(model_.seq(), 4U) << "a pass that changes nothing leaves seq alone";
  poller_.state_read(11600);
  poll(11600);
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.seq(), 5U);
}

TEST_F(PollerTest, BlockedStatusesOutrankAWaitAndAnOutageAndCountNothingDown) {
  read_and_poll(1000);
  poller_.rate_limited(30, 2000, 0);
  poller_.upstream_failed(Poller::Outage::kOffline, 2000);
  poller_.authorization_expired();
  const std::uint32_t seq = model_.seq();
  for (const std::uint64_t now_ms : {std::uint64_t{2000}, std::uint64_t{40000}}) {
    poller_.tick(now_ms);
    EXPECT_EQ(model_.status(), Status::kAuthExpired) << now_ms;
    EXPECT_EQ(model_.retry_after_s(now_ms), 0U) << now_ms;
  }
  poller_.rate_limited(10, 50000, 0);
  poller_.upstream_failed(Poller::Outage::kSpotifyUnavailable, 50000);
  EXPECT_EQ(model_.status(), Status::kAuthExpired);
  EXPECT_EQ(model_.seq(), seq);

  PlaybackModel model;
  Poller unprovisioned(model, Status::kUnprovisioned);
  unprovisioned.rate_limited(8, 0, 0);
  unprovisioned.upstream_failed(Poller::Outage::kOffline, 0);
  unprovisioned.tick(0);
  EXPECT_EQ(model.status(), Status::kUnprovisioned);
  EXPECT_EQ(model.retry_after_s(0), 0U);
  EXPECT_EQ(model.seq(), 0U);
}

// Any 429, a command's or a renewal's included, holds both polls until the
// shared wait ends.
TEST_F(PollerTest, AnyRateLimitHoldsBothPollsAndALaterShorterOneNeverShortensTheWait) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  poll(1000);
  poller_.rate_limited(30, 2000, 0);
  EXPECT_EQ(poller_.retry_after_s(), 30U);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_TRUE(poller_.rate_limit_pending(31999));

  poller_.rate_limited(2, 5000, 0);
  EXPECT_EQ(poller_.retry_after_s(), 2U) << "that 429's own wait";
  EXPECT_TRUE(poller_.rate_limit_pending(31999)) << "the wait still ends at the 30 s mark";
  EXPECT_FALSE(poller_.rate_limit_pending(32000));
  EXPECT_EQ(model_.retry_after_s(5000), 27U);

  // A longer one moves the end later; neither poll goes before it, not even
  // after a command or a Sync.
  poller_.rate_limited(60, 10000, 0);
  EXPECT_TRUE(poller_.rate_limit_pending(69999));
  EXPECT_FALSE(poller_.rate_limit_pending(70000));
  poller_.state_read(69999);
  poller_.poll_now(69999);
  EXPECT_EQ(poller_.next_due(69999), Due::kNone);
  EXPECT_EQ(poller_.next_due(70000), Due::kDevices);
  EXPECT_TRUE(poller_.poll_due(70000));

  // Each Retry-After is clamped to 1 s to a day.
  poller_.rate_limited(0, 80000, 0);
  EXPECT_EQ(poller_.retry_after_s(), 1U);
  EXPECT_FALSE(poller_.rate_limit_pending(81000));
  poller_.rate_limited(999999999, 90000, 0);
  EXPECT_EQ(poller_.retry_after_s(), 86400U);
  EXPECT_TRUE(poller_.rate_limit_pending(90000 + 86400000 - 1));
  EXPECT_FALSE(poller_.rate_limit_pending(90000 + 86400000));
}

TEST_F(PollerTest, A429WithoutARetryAfterWaitsTheRateLimitBackoffWhichAUsableReplyResets) {
  read_and_poll(1000);
  // With no jitter, four in a row wait 1, 1, 2 and 4 s.
  std::uint64_t now_ms = 2000;
  for (const std::uint64_t wait_ms : {std::uint64_t{1000}, std::uint64_t{1000},
                                      std::uint64_t{2000}, std::uint64_t{4000}}) {
    poller_.rate_limited(std::nullopt, now_ms, 0);
    EXPECT_EQ(poller_.retry_after_s(), wait_ms / 1000) << now_ms;
    EXPECT_TRUE(poller_.rate_limit_pending(now_ms + wait_ms - 1)) << now_ms;
    EXPECT_FALSE(poller_.rate_limit_pending(now_ms + wait_ms)) << now_ms;
    now_ms += wait_ms;
  }
  EXPECT_EQ(poller_.rate_limit_retry().failures, 4U);

  // A 429 with a Retry-After counts too, and so does a poll's.
  poller_.rate_limited(1, now_ms, 0);
  now_ms += 1000;
  of_kind(Kind::kRateLimited);
  poller_.state_read(now_ms);
  poll(now_ms);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 6U);
  EXPECT_EQ(poller_.retry_after_s(), 16U) << "the sixth waits 16 to 32 s";

  // A successful device poll does not end the run; a usable playback reply
  // does, so the next 429 without a Retry-After waits 1 s again.
  now_ms += 16000;
  poller_.tick(now_ms);
  listing({});
  read_and_poll_devices(now_ms);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 6U);
  playing();
  poll(now_ms);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 0U);
  poller_.rate_limited(std::nullopt, now_ms, 0);
  EXPECT_EQ(poller_.retry_after_s(), 1U);
  EXPECT_FALSE(poller_.rate_limit_pending(now_ms + 1000));
}

TEST_F(PollerTest, TheSnapshotCountsTheWaitDownInWholeSecondsRoundedUp) {
  read_and_poll(1000);
  poller_.rate_limited(8, 3500, 0);
  for (const auto& [now_ms, left_s] :
       {std::pair<std::uint64_t, std::uint32_t>{3500, 8}, {4000, 8}, {4499, 8}, {4500, 7},
        {4600, 7}, {10500, 1}, {11499, 1}, {11500, 0}, {20000, 0}}) {
    EXPECT_EQ(model_.retry_after_s(now_ms), left_s) << now_ms;
  }

  // A jittered Backoff delay of 1.5 s is a wait of 2 s, rounded up.
  poller_.tick(11500);
  poller_.rate_limited(std::nullopt, 20000, 500);
  EXPECT_EQ(poller_.retry_after_s(), 2U);
  EXPECT_EQ(model_.retry_after_s(20000), 2U);
  EXPECT_EQ(model_.retry_after_s(20501), 1U);
  EXPECT_FALSE(poller_.rate_limit_pending(21500));

  // Only while the status is rate_limited: once the wait ends, 0 even
  // before the next pass republishes the status.
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(21500), 0U);
}

TEST_F(PollerTest, RetryStatesCountEachScheduleAndSayWhenItIsNext) {
  EXPECT_EQ(poller_.playback_retry().failures, 0U);
  EXPECT_EQ(poller_.devices_retry().failures, 0U);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 0U);

  // Two failed playback polls, the second settling at 1000.
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_failed(0, 0);
  poller_.poll_sent(1000);
  poller_.poll_failed(1000, 0);
  EXPECT_EQ(poller_.playback_retry().failures, 2U);
  EXPECT_EQ(poller_.playback_retry().next_attempt_ms, 3500U);

  poller_.devices_sent(0);
  poller_.devices_failed(0, 0);
  EXPECT_EQ(poller_.devices_retry().failures, 1U);
  EXPECT_EQ(poller_.devices_retry().next_attempt_ms, 10000U);

  poller_.rate_limited(8, 3500, 0);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 1U);
  EXPECT_EQ(poller_.rate_limit_retry().next_attempt_ms, 11500U);

  // Each success resets its own count.
  poller_.state_read(11500);
  poll(11500);
  EXPECT_EQ(poller_.playback_retry().failures, 0U);
  EXPECT_EQ(poller_.playback_retry().next_attempt_ms, 11500 + kDelayMs);
  EXPECT_EQ(poller_.rate_limit_retry().failures, 0U);
  EXPECT_EQ(poller_.devices_retry().failures, 1U);
  listing({});
  poll_devices(11500);
  EXPECT_EQ(poller_.devices_retry().failures, 0U);
  EXPECT_EQ(poller_.devices_retry().next_attempt_ms, 11500 + kDevicesDelayMs);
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

TEST_F(PollerTest, PollNowCoalescesRepeatedRequestsAtTheMinimumPlaybackGap) {
  read_and_poll(1000);
  EXPECT_FALSE(poller_.poll_due(1100));
  poller_.poll_now(1100);
  poller_.poll_now(2000);
  EXPECT_FALSE(poller_.poll_due(3499));
  EXPECT_TRUE(poller_.poll_due(3500));
  poll(3500);
  EXPECT_EQ(next_due(3500, 10000), 3500 + kDelayMs) << "the cadence resumes from there";

  // It can shorten a longer backoff, but not the send-to-send floor.
  of_kind(Kind::kFailed);
  for (const std::uint64_t now_ms : {std::uint64_t{6000}, std::uint64_t{8500},
                                     std::uint64_t{11000}, std::uint64_t{13500}}) {
    poller_.state_read(now_ms);
    poll(now_ms);
  }
  EXPECT_FALSE(poller_.poll_due(13600)) << "the fourth failure waits 4 s";
  poller_.poll_now(13600);
  EXPECT_FALSE(poller_.poll_due(15999)) << "a forced poll still respects the send gap";
  EXPECT_TRUE(poller_.poll_due(16000));
}

TEST_F(PollerTest, PollNowNeverGoesBeforeAPendingRetryAfter) {
  poller_.state_read(1000);
  listing({"device-a"});
  poll_devices(1000);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 30;
  poll(1000);
  poller_.poll_now(2000);
  EXPECT_FALSE(poller_.poll_due(2000));
  EXPECT_FALSE(poller_.poll_due(30999));
  EXPECT_TRUE(poller_.poll_due(31000));
  EXPECT_FALSE(poller_.devices_due(30999));
  EXPECT_TRUE(poller_.devices_due(31000));

  // A short Retry-After still holds both poll kinds until the shared wait
  // expires, even when either send-to-send floor has already elapsed.
  reply_.retry_after_s = 1;
  poll(31000);
  poller_.poll_now(31200);
  EXPECT_FALSE(poller_.poll_due(33499));
  EXPECT_TRUE(poller_.poll_due(33500));
  EXPECT_FALSE(poller_.devices_due(31999));
  EXPECT_TRUE(poller_.devices_due(32000));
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

// --- Device poll ---------------------------------------------------------------

TEST_F(PollerTest, DevicePollIsDueAtTheFirstReadThen10sAfterEachSettles) {
  EXPECT_FALSE(poller_.devices_due(0)) << "no read yet";
  EXPECT_FALSE(poller_.devices_due(90000));
  poller_.state_read(90000);
  EXPECT_TRUE(poller_.devices_due(90000));
  poller_.devices_sent(90000);
  // In flight: never a second one, however long it takes.
  for (const std::uint64_t now_ms :
       {std::uint64_t{90001}, std::uint64_t{100000}, std::uint64_t{120000}}) {
    poller_.state_read(now_ms);
    EXPECT_FALSE(poller_.devices_due(now_ms)) << now_ms;
  }
  listing({"device-a"});
  poller_.devices_finished(devices_, 120000, 0);
  EXPECT_FALSE(poller_.devices_in_flight());
  EXPECT_EQ(devices_next_due(120000, 140000), 120000 + kDevicesDelayMs);

  // The playback poll keeps its own cadence.
  EXPECT_TRUE(poller_.poll_due(120000));
  poll(120000);
  EXPECT_EQ(next_due(120000, 140000), 120000 + kDelayMs);
  EXPECT_EQ(devices_next_due(120000, 140000), 120000 + kDevicesDelayMs);
}

TEST_F(PollerTest, DevicePollPausesWithoutReadersAndStopsOnceBlocked) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  EXPECT_TRUE(poller_.devices_due(1000 + kDevicesDelayMs));
  EXPECT_TRUE(poller_.devices_due(1000 + kMinuteMs - 1));
  EXPECT_FALSE(poller_.devices_due(1000 + kMinuteMs)) << "no read in the last minute";
  poller_.state_read(1000 + 10 * kMinuteMs);
  EXPECT_TRUE(poller_.devices_due(1000 + 10 * kMinuteMs));

  poller_.authorization_expired();
  EXPECT_FALSE(poller_.devices_due(1000 + 10 * kMinuteMs));
  EXPECT_EQ(poller_.next_due(1000 + 10 * kMinuteMs), Due::kNone);

  PlaybackModel model;
  Poller unprovisioned(model, Status::kUnprovisioned);
  unprovisioned.state_read(0);
  EXPECT_FALSE(unprovisioned.devices_due(0));
  unprovisioned.poll_now(0);
  EXPECT_EQ(unprovisioned.next_due(0), Due::kNone);
}

TEST_F(PollerTest, NextDuePutsTheDevicePollFirst) {
  EXPECT_EQ(poller_.next_due(1000), Due::kNone) << "no read yet";
  poller_.state_read(1000);
  EXPECT_EQ(poller_.next_due(1000), Due::kDevices) << "both are due at the first read";
  listing({});
  poll_devices(1000);
  EXPECT_EQ(poller_.next_due(1000), Due::kPlayback);
  poll(1000);
  EXPECT_EQ(poller_.next_due(1000), Due::kNone);
  EXPECT_EQ(poller_.next_due(1000 + kDelayMs), Due::kPlayback);
  // Both due again: the device poll goes first.
  EXPECT_EQ(poller_.next_due(1000 + kDevicesDelayMs), Due::kDevices);
}

TEST_F(PollerTest, DevicePollFailuresWaitTheLongerOf10sAndTheirOwnBackoff) {
  std::uint64_t now_ms = 0;
  // With no jitter, the n-th Backoff delay is 1, 1, 2, 4, 8, 16 and 30 s.
  for (const std::uint64_t wait_ms :
       {kDevicesDelayMs, kDevicesDelayMs, kDevicesDelayMs, kDevicesDelayMs, kDevicesDelayMs,
        std::uint64_t{16000}, std::uint64_t{30000}}) {
    poller_.state_read(now_ms);
    ASSERT_TRUE(poller_.devices_due(now_ms)) << now_ms;
    poller_.devices_sent(now_ms);
    poller_.devices_failed(now_ms, 0);
    EXPECT_FALSE(poller_.devices_in_flight());
    EXPECT_FALSE(poller_.devices_due(now_ms + wait_ms - 1)) << now_ms;
    EXPECT_TRUE(poller_.devices_due(now_ms + wait_ms)) << now_ms;
    now_ms += wait_ms;
  }

  // The playback poll's Backoff is apart: its first failure waits 2.5 s.
  poller_.state_read(now_ms);
  of_kind(Kind::kFailed);
  poll(now_ms);
  EXPECT_EQ(next_due(now_ms, now_ms + 20000), now_ms + kDelayMs);

  // A failed reply is a failure too, and a success resets the Backoff.
  devices_.clear();
  read_and_poll_devices(now_ms);
  EXPECT_EQ(devices_next_due(now_ms, now_ms + 40000), now_ms + 30000);
  now_ms += 30000;
  listing({"device-a"});
  read_and_poll_devices(now_ms);
  now_ms += kDevicesDelayMs;
  devices_.clear();
  read_and_poll_devices(now_ms);
  EXPECT_EQ(devices_next_due(now_ms, now_ms + 40000), now_ms + kDevicesDelayMs);
}

TEST_F(PollerTest, DevicePollRateLimitHoldsBothPolls) {
  read_and_poll(1000);
  const std::uint32_t seq = model_.seq();
  devices_.clear();
  devices_.kind = DevicesReply::Kind::kRateLimited;
  devices_.retry_after_s = 30;
  poll_devices(1000);
  EXPECT_EQ(poller_.retry_after_s(), 30U);
  EXPECT_EQ(model_.status(), Status::kRateLimited);
  EXPECT_EQ(model_.retry_after_s(1000), 30U);
  EXPECT_EQ(model_.seq(), seq + 1) << "only the status changed";
  ASSERT_EQ(model_.devices().size(), 1U);

  // Neither poll goes before the wait ends, not even after a command.
  poller_.poll_now(2000);
  EXPECT_FALSE(poller_.poll_due(30999));
  EXPECT_FALSE(poller_.devices_due(30999));
  EXPECT_EQ(poller_.next_due(30999), Due::kNone);
  EXPECT_TRUE(poller_.poll_due(31000));
  EXPECT_TRUE(poller_.devices_due(31000));

  // A wait under 10 s still waits 10 s for the device poll, but holds the
  // playback poll only for the wait itself; 0 counts as 1 s.
  poller_.state_read(31000);
  devices_.retry_after_s = 0;
  poll_devices(31000);
  EXPECT_EQ(poller_.retry_after_s(), 1U);
  EXPECT_FALSE(poller_.poll_due(31999));
  EXPECT_TRUE(poller_.poll_due(32000));
  EXPECT_EQ(devices_next_due(31000, 50000), 31000 + kDevicesDelayMs);

  // Long waits stop at a day.
  devices_.retry_after_s = 999999999;
  poll_devices(41000);
  EXPECT_EQ(poller_.retry_after_s(), 86400U);
}

TEST_F(PollerTest, PlaybackPollRateLimitHoldsTheDevicePollToo) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  of_kind(Kind::kRateLimited);
  reply_.retry_after_s = 30;
  poll(1000);
  EXPECT_FALSE(poller_.devices_due(1000 + kDevicesDelayMs));
  EXPECT_FALSE(poller_.devices_due(30999));
  EXPECT_TRUE(poller_.devices_due(31000));
}

TEST_F(PollerTest, PollNowBoundsBothPollKindsAndInFlightPollsAbsorbIt) {
  poller_.state_read(1000);
  listing({"device-a"});
  poll_devices(1000);
  poll(1000);
  EXPECT_EQ(poller_.next_due(1100), Due::kNone);
  poller_.poll_now(1100);
  poller_.poll_now(2000);
  EXPECT_FALSE(poller_.devices_due(3499));
  EXPECT_FALSE(poller_.poll_due(3499));
  EXPECT_EQ(poller_.next_due(3500), Due::kDevices);

  // A playback poll in flight absorbs it; the device poll can still go.
  poller_.poll_sent(3500);
  poller_.poll_now(3600);
  EXPECT_FALSE(poller_.poll_due(3600));
  EXPECT_TRUE(poller_.devices_due(3600));
  poller_.devices_sent(3600);
  poller_.poll_finished(reply_, 3700, 0);

  // Now the device poll is in flight and absorbs a repeated request. The
  // playback poll may be forced, but only to its send-to-send boundary.
  poller_.poll_now(3800);
  EXPECT_FALSE(poller_.devices_due(3800));
  EXPECT_FALSE(poller_.poll_due(5999));
  EXPECT_TRUE(poller_.poll_due(6000));
  poller_.devices_finished(devices_, 3900, 0);
  EXPECT_EQ(devices_next_due(3900, 20000), 13900);

  // Once the device poll settles, another force still respects the send gap.
  poller_.poll_now(4000);
  EXPECT_FALSE(poller_.devices_due(6099));
  EXPECT_TRUE(poller_.devices_due(6100));
  poller_.devices_sent(6100);
  poller_.devices_finished(devices_, 6150, 0);
  poller_.poll_now(6200);
  EXPECT_FALSE(poller_.devices_due(8599));
  EXPECT_TRUE(poller_.devices_due(8600));
}

TEST_F(PollerTest, DevicePollListsDevicesInOrderAndNoneActive) {
  listing({"device-a", "device-b"});
  devices_.devices[0].active = true;  // Never taken from the device poll.
  read_and_poll_devices(1000);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-b"}));
  EXPECT_EQ(model_.devices()[0].name, std::string_view("Listed device-a"));
  EXPECT_EQ(model_.devices()[1].type, std::string_view("Computer"));
  EXPECT_TRUE(model_.active_device_id().empty());
  EXPECT_EQ(model_.seq(), 1U);
}

TEST_F(PollerTest, DevicePollChangesOnlyTheDeviceList) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  EXPECT_EQ(model_.status(), Status::kStarting) << "only a playback poll ends starting";
  EXPECT_FALSE(model_.last_success_ms());
  EXPECT_FALSE(model_.track());
  EXPECT_EQ(model_.volume(), Volume{});
  EXPECT_EQ(model_.seq(), 1U);

  poll(1000);
  ASSERT_EQ(model_.seq(), 2U);
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000 + kDevicesDelayMs);
  EXPECT_EQ(model_.seq(), 3U);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-id-1*", "device-a", "device-b"}));
  EXPECT_EQ(model_.status(), Status::kPlaying);
  EXPECT_EQ(model_.last_success_ms(), 1000U);
  ASSERT_TRUE(model_.track());
  EXPECT_EQ(model_.track()->title, std::string_view("Placeholder Title"));
  EXPECT_EQ(model_.progress_ms(), 168000U);
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-id-1"));
  EXPECT_EQ(model_.volume(), (Volume{true, 40}));
  EXPECT_EQ(model_.retry_after_s(1000 + kDevicesDelayMs), 0U);

  // The same list again changes nothing.
  read_and_poll_devices(1000 + 2 * kDevicesDelayMs);
  EXPECT_EQ(model_.seq(), 3U);
}

// A list that only loses its trailing entries has changed too, though every
// entry still listed is the same.
TEST_F(PollerTest, DevicePollThatDropsTrailingEntriesCountsAsOneChange) {
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000);
  ASSERT_EQ(model_.seq(), 1U);

  listing({"device-a"});
  read_and_poll_devices(1000 + kDevicesDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a"}));
  EXPECT_EQ(model_.seq(), 2U);

  listing({});
  read_and_poll_devices(1000 + 2 * kDevicesDelayMs);
  EXPECT_TRUE(listed().empty());
  EXPECT_EQ(model_.seq(), 3U);
}

// The merge row: the device poll lists A and B, the playback poll reports B.
TEST_F(PollerTest, PlaybackDeviceTakesThePlaceOfItsListedEntry) {
  listing({"device-a", "device-id-1"});
  read_and_poll_devices(1000);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-id-1"}));
  poll(1000);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-id-1*"}));
  EXPECT_EQ(model_.devices()[1], *reply_.device) << "with the playback poll's fields";
  EXPECT_EQ(model_.devices()[0].name, std::string_view("Listed device-a"));
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-id-1"));
  EXPECT_EQ(model_.seq(), 2U);

  // A device poll with other fields for the playback device changes nothing.
  devices_.devices[1].supports_volume = true;
  ASSERT_TRUE(devices_.devices[1].name.assign("Renamed"));
  read_and_poll_devices(1000 + kDevicesDelayMs);
  EXPECT_EQ(model_.devices()[1], *reply_.device);
  EXPECT_EQ(model_.seq(), 2U);

  // The playback poll alone moves the active device.
  ASSERT_TRUE(reply_.device->id.assign("device-a"));
  poll(1000 + kDevicesDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a*", "device-id-1"}));
  EXPECT_EQ(model_.devices()[1].name, std::string_view("Renamed"));
  EXPECT_EQ(model_.active_device_id(), std::string_view("device-a"));
  EXPECT_EQ(model_.seq(), 3U);
}

TEST_F(PollerTest, UnlistedPlaybackDeviceGoesFirst) {
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000);
  poll(1000);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-id-1*", "device-a", "device-b"}));
  EXPECT_EQ(model_.devices()[0], *reply_.device);

  // A playback poll before any device poll lists only its device.
  PlaybackModel model;
  Poller poller(model, Status::kStarting);
  poller.state_read(0);
  poller.poll_sent(0);
  poller.poll_finished(reply_, 0, 0);
  ASSERT_EQ(model.devices().size(), 1U);
  EXPECT_EQ(model.devices()[0], *reply_.device);
}

TEST_F(PollerTest, SixteenListedDevicesLoseTheLastToAnUnlistedPlaybackDevice) {
  const std::vector<std::string> ids = numbered(PlaybackModel::kMaxDevices);
  listing(ids);
  read_and_poll_devices(1000);
  ASSERT_EQ(model_.devices().size(), PlaybackModel::kMaxDevices);
  poll(1000);
  std::vector<std::string> expected = {"device-id-1*"};
  expected.insert(expected.end(), ids.begin(), ids.end() - 1);
  EXPECT_EQ(listed(), expected);

  // Listed, it takes its own entry's place instead.
  listing(numbered(PlaybackModel::kMaxDevices - 1));
  ASSERT_TRUE(devices_.devices[devices_.count++].id.assign("device-id-1"));
  read_and_poll_devices(1000 + kDevicesDelayMs);
  expected = numbered(PlaybackModel::kMaxDevices - 1);
  expected.push_back("device-id-1*");
  EXPECT_EQ(listed(), expected);
}

TEST_F(PollerTest, NothingPlayingLeavesTheDevicePollsListWithNoneActive) {
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000);
  poll(1000);
  ASSERT_EQ(listed(), (std::vector<std::string>{"device-id-1*", "device-a", "device-b"}));
  of_kind(Kind::kNoPlayback);
  poll(1000 + kDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-b"}));
  EXPECT_TRUE(model_.active_device_id().empty());
  EXPECT_EQ(model_.status(), Status::kIdle);
}

TEST_F(PollerTest, PlaybackDeviceWithoutAnIdIsListedFirst) {
  listing({"device-a"});
  read_and_poll_devices(1000);
  reply_.device->id.clear();  // A null or over-long ID.
  poll(1000);
  EXPECT_EQ(listed(), (std::vector<std::string>{"*", "device-a"}));
  EXPECT_EQ(model_.devices()[0].name, std::string_view("Placeholder Speaker"));
  EXPECT_TRUE(model_.active_device_id().empty());
}

TEST_F(PollerTest, RateLimitedOrFailedDevicePollKeepsTheList) {
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000);
  const std::uint32_t seq = model_.seq();

  devices_.clear();
  read_and_poll_devices(1000 + kDevicesDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-b"}));
  EXPECT_EQ(model_.seq(), seq);
  devices_.kind = DevicesReply::Kind::kRateLimited;
  devices_.retry_after_s = 1;
  read_and_poll_devices(1000 + 2 * kDevicesDelayMs);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-b"}));
  EXPECT_EQ(model_.seq(), seq + 1) << "the status went to rate_limited";
  poller_.tick(1000 + 3 * kDevicesDelayMs);
  EXPECT_EQ(model_.seq(), seq + 2) << "and back to starting";
  poller_.state_read(1000 + 3 * kDevicesDelayMs);
  poller_.devices_sent(1000 + 3 * kDevicesDelayMs);
  poller_.devices_failed(1000 + 3 * kDevicesDelayMs, 0);
  EXPECT_EQ(listed(), (std::vector<std::string>{"device-a", "device-b"}));
  EXPECT_EQ(model_.seq(), seq + 2);
}

TEST_F(PollerTest, AuthorizationExpiredClearsTheDeviceList) {
  listing({"device-a", "device-b"});
  read_and_poll_devices(1000);
  poll(1000);
  ASSERT_EQ(model_.devices().size(), 3U);
  poller_.authorization_expired();
  expect_nothing_playing();

  // Latched: a device reply cannot bring the list back.
  poller_.devices_finished(devices_, 30000, 0);
  EXPECT_TRUE(model_.devices().empty());
  poller_.state_read(30000);
  EXPECT_FALSE(poller_.devices_due(30000));
}

}  // namespace
}  // namespace picoloco::core
