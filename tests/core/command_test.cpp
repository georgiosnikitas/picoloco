#include "core/command.hpp"

#include <optional>

#include <gtest/gtest.h>

#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/poller.hpp"
#include "core/status.hpp"

namespace picoloco::core {
namespace {

using Device = PlaybackModel::Device;

Device device(bool active, bool restricted) {
  Device result;
  EXPECT_TRUE(result.id.assign("device-id-1"));
  EXPECT_TRUE(result.name.assign("Placeholder Speaker"));
  result.active = active;
  result.restricted = restricted;
  return result;
}

TEST(CommandTest, KindsBelongToTheirClass) {
  EXPECT_EQ(class_of(CommandKind::kPlay), CommandClass::kTransport);
  EXPECT_EQ(class_of(CommandKind::kPause), CommandClass::kTransport);
  EXPECT_EQ(class_of(CommandKind::kNext), CommandClass::kTransport);
  EXPECT_EQ(class_of(CommandKind::kPrev), CommandClass::kTransport);
  EXPECT_EQ(class_of(CommandKind::kVolume), CommandClass::kVolume);
  EXPECT_EQ(class_of(CommandKind::kDevice), CommandClass::kDevice);
  static_assert(kCommandClassCount == 3);
}

TEST(CommandTest, NamesMatchTheSnapshotVocabulary) {
  EXPECT_EQ(to_string(CommandClass::kTransport), "transport");
  EXPECT_EQ(to_string(CommandClass::kVolume), "volume");
  EXPECT_EQ(to_string(CommandClass::kDevice), "device");

  EXPECT_EQ(to_string(CommandKind::kPlay), "play");
  EXPECT_EQ(to_string(CommandKind::kPause), "pause");
  EXPECT_EQ(to_string(CommandKind::kNext), "next");
  EXPECT_EQ(to_string(CommandKind::kPrev), "prev");
  EXPECT_EQ(to_string(CommandKind::kVolume), "volume");
  EXPECT_EQ(to_string(CommandKind::kDevice), "device");

  EXPECT_EQ(to_string(CommandState::kQueued), "queued");
  EXPECT_EQ(to_string(CommandState::kSent), "sent");
  EXPECT_EQ(to_string(CommandState::kDone), "done");
  EXPECT_EQ(to_string(CommandState::kFailed), "failed");
  EXPECT_EQ(to_string(CommandState::kSuperseded), "superseded");
}

TEST(CommandTest, ErrorCodesMatchTheApiVocabulary) {
  EXPECT_EQ(to_string(ApiError::kBadRequest), "BAD_REQUEST");
  EXPECT_EQ(to_string(ApiError::kNoActiveDevice), "NO_ACTIVE_DEVICE");
  EXPECT_EQ(to_string(ApiError::kRestrictedDevice), "RESTRICTED_DEVICE");
  EXPECT_EQ(to_string(ApiError::kVolumeUnsupported), "VOLUME_UNSUPPORTED");
  EXPECT_EQ(to_string(ApiError::kRateLimited), "RATE_LIMITED");
  EXPECT_EQ(to_string(ApiError::kUnprovisioned), "UNPROVISIONED");
  EXPECT_EQ(to_string(ApiError::kOffline), "OFFLINE");
  EXPECT_EQ(to_string(ApiError::kAuthExpired), "AUTH_EXPIRED");
  EXPECT_EQ(to_string(ApiError::kStarting), "STARTING");
  EXPECT_EQ(to_string(ApiError::kUpstreamTimeout), "UPSTREAM_TIMEOUT");
  EXPECT_EQ(to_string(ApiError::kUpstreamRejected), "UPSTREAM_REJECTED");
}

TEST(CommandTest, IsUsableAtCompileTime) {
  static_assert(to_string(CommandKind::kPrev) == "prev");
  static_assert(to_string(ApiError::kUpstreamTimeout) == "UPSTREAM_TIMEOUT");
  static_assert(class_of(CommandKind::kVolume) == CommandClass::kVolume);
}

TEST(CommandTest, StatusesThatAreNotReadyRejectWhateverTheDevice) {
  const Device usable = device(true, false);
  EXPECT_EQ(check_transport(Status::kUnprovisioned, &usable), ApiError::kUnprovisioned);
  EXPECT_EQ(check_transport(Status::kAuthExpired, &usable), ApiError::kAuthExpired);
  EXPECT_EQ(check_transport(Status::kStarting, &usable), ApiError::kStarting);
  EXPECT_EQ(check_transport(Status::kOffline, &usable), ApiError::kOffline);
  EXPECT_EQ(check_transport(Status::kRateLimited, &usable), ApiError::kRateLimited);
  EXPECT_EQ(check_transport(Status::kNoActiveDevice, &usable), ApiError::kNoActiveDevice);

  // The status goes first.
  const Device restricted = device(true, true);
  EXPECT_EQ(check_transport(Status::kStarting, nullptr), ApiError::kStarting);
  EXPECT_EQ(check_transport(Status::kRateLimited, &restricted), ApiError::kRateLimited);
}

TEST(CommandTest, OtherStatusesDependOnTheActiveDevice) {
  const Device usable = device(true, false);
  const Device restricted = device(true, true);
  for (const Status status :
       {Status::kPlaying, Status::kPaused, Status::kIdle, Status::kSpotifyUnavailable}) {
    SCOPED_TRACE(to_string(status));
    EXPECT_EQ(check_transport(status, &usable), std::nullopt);
    EXPECT_EQ(check_transport(status, nullptr), ApiError::kNoActiveDevice);
    EXPECT_EQ(check_transport(status, &restricted), ApiError::kRestrictedDevice);
  }
}

TEST(CommandTest, TargetNeedsAnActiveDeviceThatIsNotRestricted) {
  const Device usable = device(true, false);
  const Device restricted = device(true, true);
  EXPECT_EQ(check_transport_target(&usable), std::nullopt);
  EXPECT_EQ(check_transport_target(nullptr), ApiError::kNoActiveDevice);
  EXPECT_EQ(check_transport_target(&restricted), ApiError::kRestrictedDevice);
}

TEST(CommandTest, ActiveDeviceIsTheFirstDeviceWithActive) {
  PlaybackModel model;
  Poller poller(model, Status::kStarting);
  EXPECT_EQ(active_device(model), nullptr);

  PlayerReply reply;
  reply.kind = PlayerReply::Kind::kPlayback;
  reply.device = device(false, false);
  poller.state_read(0);
  poller.poll_sent(0);
  poller.poll_finished(reply, 0, 0);
  ASSERT_EQ(model.devices().size(), 1U);
  EXPECT_EQ(active_device(model), nullptr);

  reply.device->active = true;
  poller.poll_sent(2500);
  poller.poll_finished(reply, 2500, 0);
  ASSERT_NE(active_device(model), nullptr);
  EXPECT_EQ(active_device(model), &model.devices()[0]);
}

}  // namespace
}  // namespace picoloco::core
