#include "core/command.hpp"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include "core/devices_reply.hpp"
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

// A model listing `devices` from a device poll, with nothing playing.
void list_devices(Poller& poller, std::initializer_list<Device> devices) {
  DevicesReply reply;
  reply.kind = DevicesReply::Kind::kDevices;
  for (const Device& listed : devices) {
    reply.devices[reply.count++] = listed;
  }
  poller.state_read(0);
  poller.devices_sent(0);
  poller.devices_finished(reply, 0, 0);
}

Device named(std::string_view id, bool restricted = false) {
  Device result;
  EXPECT_TRUE(result.id.assign(id));
  EXPECT_TRUE(result.name.assign("Placeholder Speaker"));
  result.restricted = restricted;
  return result;
}

TEST(CommandTest, FindDeviceMatchesTheExactIdOfAListedDevice) {
  PlaybackModel model;
  Poller poller(model, Status::kStarting);
  list_devices(poller, {named("device-a"), named("device-b", true)});
  ASSERT_EQ(model.devices().size(), 2U);
  EXPECT_EQ(find_device(model, "device-a"), &model.devices()[0]);
  EXPECT_EQ(find_device(model, "device-b"), &model.devices()[1]);
  for (const std::string_view id : {"device", "device-a ", "DEVICE-A", "device-c"}) {
    EXPECT_EQ(find_device(model, id), nullptr) << id;
  }
  EXPECT_EQ(find_device(model, std::string_view("device-a\0", 9)), nullptr);
}

TEST(CommandTest, FindDeviceNeverMatchesAnEmptyId) {
  PlaybackModel model;
  Poller poller(model, Status::kStarting);
  EXPECT_EQ(find_device(model, ""), nullptr);

  // The playback poll lists an active device without an ID.
  PlayerReply reply;
  reply.kind = PlayerReply::Kind::kPlayback;
  reply.device = device(true, false);
  reply.device->id.clear();
  poller.state_read(0);
  poller.poll_sent(0);
  poller.poll_finished(reply, 0, 0);
  ASSERT_EQ(model.devices().size(), 1U);
  ASSERT_TRUE(model.devices()[0].id.empty());
  EXPECT_EQ(find_device(model, ""), nullptr);
}

TEST(CommandTest, DeviceStatusesThatAreNotReadyRejectWhateverTheTarget) {
  const Device usable = named("device-a");
  const Device restricted = named("device-b", true);
  for (const Device* target : {&usable, &restricted, static_cast<const Device*>(nullptr)}) {
    EXPECT_EQ(check_device(Status::kUnprovisioned, target), ApiError::kUnprovisioned);
    EXPECT_EQ(check_device(Status::kAuthExpired, target), ApiError::kAuthExpired);
    EXPECT_EQ(check_device(Status::kStarting, target), ApiError::kStarting);
    EXPECT_EQ(check_device(Status::kOffline, target), ApiError::kOffline);
    EXPECT_EQ(check_device(Status::kRateLimited, target), ApiError::kRateLimited);
  }
}

TEST(CommandTest, OtherStatusesAcceptAListedTargetThatIsNotRestricted) {
  const Device usable = named("device-a");
  const Device restricted = named("device-b", true);
  Device active = named("device-c");
  active.active = true;
  for (const Status status : {Status::kIdle, Status::kNoActiveDevice, Status::kSpotifyUnavailable,
                              Status::kPaused, Status::kPlaying}) {
    SCOPED_TRACE(to_string(status));
    EXPECT_EQ(check_device(status, &usable), std::nullopt);
    EXPECT_EQ(check_device(status, &active), std::nullopt) << "already active still passes";
    EXPECT_EQ(check_device(status, nullptr), ApiError::kNoActiveDevice) << "unknown";
    EXPECT_EQ(check_device(status, &restricted), ApiError::kRestrictedDevice);
  }
  static_assert(kStatusCount == 10);  // Five statuses here, and five in the test before.
}

using Volume = PlaybackModel::Volume;

Volume volume(bool supported, std::optional<std::uint8_t> percent) {
  Volume result;
  result.supported = supported;
  result.percent = percent;
  return result;
}

TEST(CommandTest, VolumeStatusesThatAreNotReadyRejectWhateverTheDeviceAndVolume) {
  const Device usable = device(true, false);
  const Volume known = volume(true, 59);
  EXPECT_EQ(check_volume(Status::kUnprovisioned, &usable, known), ApiError::kUnprovisioned);
  EXPECT_EQ(check_volume(Status::kAuthExpired, &usable, known), ApiError::kAuthExpired);
  EXPECT_EQ(check_volume(Status::kStarting, &usable, known), ApiError::kStarting);
  EXPECT_EQ(check_volume(Status::kOffline, &usable, known), ApiError::kOffline);
  EXPECT_EQ(check_volume(Status::kRateLimited, &usable, known), ApiError::kRateLimited);
  EXPECT_EQ(check_volume(Status::kNoActiveDevice, &usable, known), ApiError::kNoActiveDevice);

  // The status goes first.
  const Device restricted = device(true, true);
  EXPECT_EQ(check_volume(Status::kStarting, nullptr, Volume{}), ApiError::kStarting);
  EXPECT_EQ(check_volume(Status::kRateLimited, &restricted, Volume{}), ApiError::kRateLimited);
  EXPECT_EQ(check_volume(Status::kOffline, &usable, volume(false, std::nullopt)),
            ApiError::kOffline);
}

TEST(CommandTest, OtherStatusesDependOnTheActiveDeviceThenItsVolume) {
  const Device usable = device(true, false);
  const Device restricted = device(true, true);
  const Volume known = volume(true, 59);
  for (const Status status :
       {Status::kPlaying, Status::kPaused, Status::kIdle, Status::kSpotifyUnavailable}) {
    SCOPED_TRACE(to_string(status));
    EXPECT_EQ(check_volume(status, &usable, known), std::nullopt);
    EXPECT_EQ(check_volume(status, &usable, volume(true, 0)), std::nullopt) << "0 is a level";
    EXPECT_EQ(check_volume(status, &usable, volume(true, 100)), std::nullopt);
    EXPECT_EQ(check_volume(status, nullptr, known), ApiError::kNoActiveDevice);
    EXPECT_EQ(check_volume(status, &restricted, known), ApiError::kRestrictedDevice);
    EXPECT_EQ(check_volume(status, &usable, volume(false, 59)), ApiError::kVolumeUnsupported);
    EXPECT_EQ(check_volume(status, &usable, volume(true, std::nullopt)),
              ApiError::kVolumeUnsupported);
    // The device goes before the volume.
    EXPECT_EQ(check_volume(status, nullptr, Volume{}), ApiError::kNoActiveDevice);
    EXPECT_EQ(check_volume(status, &restricted, Volume{}), ApiError::kRestrictedDevice);
  }
  static_assert(kStatusCount == 10);  // Four statuses here, and six in the test before.
}

TEST(CommandTest, VolumeTargetNeedsAnUnrestrictedActiveDeviceAndAKnownSupportedVolume) {
  const Device usable = device(true, false);
  const Device restricted = device(true, true);
  EXPECT_EQ(check_volume_target(&usable, volume(true, 59)), std::nullopt);
  EXPECT_EQ(check_volume_target(&usable, volume(true, 0)), std::nullopt);
  EXPECT_EQ(check_volume_target(nullptr, volume(true, 59)), ApiError::kNoActiveDevice);
  EXPECT_EQ(check_volume_target(&restricted, volume(true, 59)), ApiError::kRestrictedDevice);
  EXPECT_EQ(check_volume_target(&usable, volume(false, 59)), ApiError::kVolumeUnsupported);
  EXPECT_EQ(check_volume_target(&usable, volume(true, std::nullopt)),
            ApiError::kVolumeUnsupported);
  EXPECT_EQ(check_volume_target(&usable, Volume{}), ApiError::kVolumeUnsupported);
}

}  // namespace
}  // namespace picoloco::core
