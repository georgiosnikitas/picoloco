#include "core/command_queue.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include "core/command.hpp"

namespace picoloco::core {
namespace {

using Command = CommandQueue::Command;

class CommandQueueTest : public ::testing::Test {
 protected:
  // The latest command of `command_class`; fails the test when there is none.
  const Command& latest(CommandClass command_class) {
    const Command* command = queue_.latest(command_class);
    EXPECT_NE(command, nullptr) << to_string(command_class);
    static const Command kNone{};
    return command != nullptr ? *command : kNone;
  }

  std::uint32_t next_id() const {
    const Command* command = queue_.next();
    return command != nullptr ? command->id : 0;
  }

  CommandQueue queue_;
};

TEST_F(CommandQueueTest, StartsEmpty) {
  EXPECT_EQ(queue_.latest(CommandClass::kTransport), nullptr);
  EXPECT_EQ(queue_.latest(CommandClass::kVolume), nullptr);
  EXPECT_EQ(queue_.latest(CommandClass::kDevice), nullptr);
  EXPECT_EQ(queue_.next(), nullptr);
  EXPECT_FALSE(queue_.waiting());
  EXPECT_EQ(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.revision(), 0U);
}

TEST_F(CommandQueueTest, IdsCountUpFromOneAcrossEveryClass) {
  EXPECT_EQ(queue_.enqueue(CommandKind::kNext, 10).id, 1U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kVolume, 20).id, 2U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kDevice, 30).id, 3U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kPause, 40).id, 4U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kVolume, 50).id, 5U);
}

TEST_F(CommandQueueTest, EachClassKeepsItsLatestCommand) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kPlay, 10).id, 1U);
  ASSERT_EQ(queue_.enqueue(CommandKind::kVolume, 20).id, 2U);
  const Command& transport = latest(CommandClass::kTransport);
  EXPECT_EQ(transport.id, 1U);
  EXPECT_EQ(transport.kind, CommandKind::kPlay);
  EXPECT_EQ(transport.state, CommandState::kQueued);
  EXPECT_EQ(transport.error, std::nullopt);
  EXPECT_EQ(transport.accepted_ms, 10U);
  EXPECT_EQ(latest(CommandClass::kVolume).id, 2U);
  EXPECT_EQ(latest(CommandClass::kVolume).kind, CommandKind::kVolume);
  EXPECT_EQ(queue_.latest(CommandClass::kDevice), nullptr);
}

TEST_F(CommandQueueTest, ANewerCommandSupersedesAQueuedOneThatIsNeverSent) {
  const CommandQueue::Accepted first = queue_.enqueue(CommandKind::kNext, 10);
  EXPECT_EQ(first.superseded_id, 0U);
  const CommandQueue::Accepted second = queue_.enqueue(CommandKind::kPrev, 20);
  EXPECT_EQ(second.id, 2U);
  EXPECT_EQ(second.superseded_id, 1U);
  EXPECT_EQ(latest(CommandClass::kTransport).id, 2U);
  EXPECT_EQ(latest(CommandClass::kTransport).kind, CommandKind::kPrev);

  // Only the newer one is ever sent.
  ASSERT_EQ(next_id(), 2U);
  queue_.sent();
  EXPECT_FALSE(queue_.waiting());
  queue_.finished(std::nullopt);
  EXPECT_FALSE(queue_.waiting());
  EXPECT_EQ(latest(CommandClass::kTransport).id, 2U);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kDone);

  // Other classes never supersede each other.
  EXPECT_EQ(queue_.enqueue(CommandKind::kVolume, 30).superseded_id, 0U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kDevice, 40).superseded_id, 0U);
  EXPECT_EQ(queue_.enqueue(CommandKind::kPlay, 50).superseded_id, 0U);
}

TEST_F(CommandQueueTest, ASentCommandSurvivesANewerOne) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kNext, 10).id, 1U);
  queue_.sent();
  const CommandQueue::Accepted newer = queue_.enqueue(CommandKind::kPause, 20);
  EXPECT_EQ(newer.superseded_id, 0U) << "a sent command is never superseded";
  ASSERT_NE(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.in_flight()->id, 1U);
  EXPECT_EQ(queue_.in_flight()->state, CommandState::kSent);
  EXPECT_EQ(latest(CommandClass::kTransport).id, 2U);
  EXPECT_EQ(next_id(), 2U);

  // Nothing else goes into flight while one is there.
  queue_.sent();
  EXPECT_EQ(queue_.in_flight()->id, 1U);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kQueued);

  // The sent one finishes without touching the newer one, which goes next.
  queue_.finished(std::nullopt);
  EXPECT_EQ(queue_.in_flight(), nullptr);
  EXPECT_EQ(latest(CommandClass::kTransport).id, 2U);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kQueued);
  EXPECT_EQ(next_id(), 2U);
  queue_.sent();
  queue_.finished(ApiError::kUpstreamRejected);
  EXPECT_EQ(latest(CommandClass::kTransport).id, 2U);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kFailed);
}

TEST_F(CommandQueueTest, NextIsTheOldestQueuedCommandOfAnyClass) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kNext, 10).id, 1U);
  ASSERT_EQ(queue_.enqueue(CommandKind::kVolume, 20).id, 2U);
  ASSERT_EQ(queue_.enqueue(CommandKind::kDevice, 30).id, 3U);
  ASSERT_EQ(queue_.enqueue(CommandKind::kPrev, 40).id, 4U);    // Supersedes 1.
  ASSERT_EQ(queue_.enqueue(CommandKind::kVolume, 50).id, 5U);  // Supersedes 2.
  for (const std::uint32_t id : {3U, 4U, 5U}) {
    ASSERT_TRUE(queue_.waiting());
    EXPECT_EQ(next_id(), id);
    queue_.sent();
    queue_.finished(std::nullopt);
  }
  EXPECT_FALSE(queue_.waiting());
}

TEST_F(CommandQueueTest, StatesMoveFromQueuedToSentToDoneOrFailed) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kPlay, 10).id, 1U);
  queue_.sent();
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kSent);
  EXPECT_FALSE(queue_.waiting());
  queue_.finished(std::nullopt);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kDone);
  EXPECT_EQ(latest(CommandClass::kTransport).error, std::nullopt);

  ASSERT_EQ(queue_.enqueue(CommandKind::kPause, 20).id, 2U);
  queue_.sent();
  queue_.finished(ApiError::kNoActiveDevice);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kFailed);
  EXPECT_EQ(latest(CommandClass::kTransport).error, ApiError::kNoActiveDevice);

  // A command that is never sent fails straight from queued.
  ASSERT_EQ(queue_.enqueue(CommandKind::kNext, 30).id, 3U);
  queue_.fail_next(ApiError::kUpstreamTimeout);
  EXPECT_EQ(latest(CommandClass::kTransport).id, 3U);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kFailed);
  EXPECT_EQ(latest(CommandClass::kTransport).error, ApiError::kUpstreamTimeout);
  EXPECT_FALSE(queue_.waiting());
  EXPECT_EQ(queue_.in_flight(), nullptr);
}

TEST_F(CommandQueueTest, FailNextFailsOnlyTheOldestQueued) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kVolume, 10).id, 1U);
  ASSERT_EQ(queue_.enqueue(CommandKind::kNext, 20).id, 2U);
  queue_.fail_next(ApiError::kUpstreamRejected);
  EXPECT_EQ(latest(CommandClass::kVolume).state, CommandState::kFailed);
  EXPECT_EQ(latest(CommandClass::kTransport).state, CommandState::kQueued);
  EXPECT_EQ(next_id(), 2U);
}

TEST_F(CommandQueueTest, FinishedResultReachesLatestOnlyWhileTheIdsMatch) {
  ASSERT_EQ(queue_.enqueue(CommandKind::kNext, 10).id, 1U);
  queue_.sent();
  ASSERT_EQ(queue_.enqueue(CommandKind::kPrev, 20).id, 2U);
  queue_.finished(ApiError::kRateLimited);
  const Command& transport = latest(CommandClass::kTransport);
  EXPECT_EQ(transport.id, 2U);
  EXPECT_EQ(transport.kind, CommandKind::kPrev);
  EXPECT_EQ(transport.state, CommandState::kQueued);
  EXPECT_EQ(transport.error, std::nullopt);
}

TEST_F(CommandQueueTest, NothingHappensWithoutACommandToActOn) {
  queue_.sent();
  queue_.finished(ApiError::kOffline);
  queue_.fail_next(ApiError::kOffline);
  EXPECT_EQ(queue_.revision(), 0U);
  EXPECT_EQ(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.latest(CommandClass::kTransport), nullptr);
}

TEST_F(CommandQueueTest, RevisionGoesUpWithEveryChange) {
  std::uint32_t revision = queue_.revision();
  const auto changed = [&] {
    const bool up = queue_.revision() > revision;
    revision = queue_.revision();
    return up;
  };
  queue_.enqueue(CommandKind::kNext, 10);
  EXPECT_TRUE(changed());
  queue_.enqueue(CommandKind::kPrev, 20);
  EXPECT_TRUE(changed());
  queue_.sent();
  EXPECT_TRUE(changed());
  queue_.enqueue(CommandKind::kPlay, 30);
  EXPECT_TRUE(changed());
  queue_.finished(std::nullopt);
  EXPECT_TRUE(changed());
  queue_.fail_next(ApiError::kUpstreamTimeout);
  EXPECT_TRUE(changed());
  EXPECT_FALSE(changed());
}

TEST_F(CommandQueueTest, ACommandIsOverdueFiveSecondsAfterItsAcceptance) {
  queue_.enqueue(CommandKind::kNext, 1000);
  ASSERT_NE(queue_.next(), nullptr);
  const Command& command = *queue_.next();
  EXPECT_FALSE(CommandQueue::overdue(command, 1000));
  EXPECT_FALSE(CommandQueue::overdue(command, 5999));
  EXPECT_TRUE(CommandQueue::overdue(command, 6000));
  EXPECT_TRUE(CommandQueue::overdue(command, 60000));
}

TEST_F(CommandQueueTest, ADeviceCommandCarriesItsTargetThroughSentAndFinished) {
  const CommandQueue::Accepted accepted = queue_.enqueue_device("device-b", 10);
  EXPECT_EQ(accepted.id, 1U);
  EXPECT_EQ(accepted.superseded_id, 0U);
  EXPECT_EQ(latest(CommandClass::kDevice).kind, CommandKind::kDevice);
  EXPECT_EQ(latest(CommandClass::kDevice).state, CommandState::kQueued);
  EXPECT_EQ(latest(CommandClass::kDevice).accepted_ms, 10U);
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));
  ASSERT_NE(queue_.next(), nullptr);
  EXPECT_EQ(queue_.next()->device_id, std::string_view("device-b"));

  queue_.sent();
  ASSERT_NE(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.in_flight()->device_id, std::string_view("device-b"));
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));
  queue_.finished(std::nullopt);
  EXPECT_EQ(latest(CommandClass::kDevice).state, CommandState::kDone);
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));

  // Other kinds carry no target.
  queue_.enqueue(CommandKind::kNext, 20);
  EXPECT_TRUE(latest(CommandClass::kTransport).device_id.empty());
}

TEST_F(CommandQueueTest, ANewerDeviceCommandSupersedesAQueuedOneWithItsOwnTarget) {
  ASSERT_EQ(queue_.enqueue_device("device-a", 10).id, 1U);
  const CommandQueue::Accepted newer = queue_.enqueue_device("device-b", 20);
  EXPECT_EQ(newer.id, 2U);
  EXPECT_EQ(newer.superseded_id, 1U);
  EXPECT_EQ(latest(CommandClass::kDevice).id, 2U);
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));
  ASSERT_EQ(next_id(), 2U);
  EXPECT_EQ(queue_.next()->device_id, std::string_view("device-b"));
}

TEST_F(CommandQueueTest, ADeviceCommandInFlightKeepsItsTargetBehindANewerOne) {
  ASSERT_EQ(queue_.enqueue_device("device-a", 10).id, 1U);
  queue_.sent();
  EXPECT_EQ(queue_.enqueue_device("device-b", 20).superseded_id, 0U);
  ASSERT_NE(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.in_flight()->id, 1U);
  EXPECT_EQ(queue_.in_flight()->device_id, std::string_view("device-a"));
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));

  // The newer one keeps its target once the older one finishes.
  queue_.finished(ApiError::kNoActiveDevice);
  EXPECT_EQ(latest(CommandClass::kDevice).id, 2U);
  EXPECT_EQ(latest(CommandClass::kDevice).state, CommandState::kQueued);
  EXPECT_EQ(latest(CommandClass::kDevice).device_id, std::string_view("device-b"));
  queue_.sent();
  EXPECT_EQ(queue_.in_flight()->device_id, std::string_view("device-b"));
}

TEST_F(CommandQueueTest, AVolumeCommandCarriesItsLevelThroughSentAndFinished) {
  const CommandQueue::Accepted accepted = queue_.enqueue_volume(30, 10);
  EXPECT_EQ(accepted.id, 1U);
  EXPECT_EQ(accepted.superseded_id, 0U);
  EXPECT_EQ(latest(CommandClass::kVolume).kind, CommandKind::kVolume);
  EXPECT_EQ(latest(CommandClass::kVolume).state, CommandState::kQueued);
  EXPECT_EQ(latest(CommandClass::kVolume).accepted_ms, 10U);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 30U);
  EXPECT_TRUE(latest(CommandClass::kVolume).device_id.empty());
  ASSERT_NE(queue_.next(), nullptr);
  EXPECT_EQ(queue_.next()->volume_percent, 30U);

  queue_.sent();
  ASSERT_NE(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.in_flight()->volume_percent, 30U);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 30U);
  queue_.finished(std::nullopt);
  EXPECT_EQ(latest(CommandClass::kVolume).state, CommandState::kDone);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 30U);

  // Other kinds carry no level, even after a volume command.
  queue_.enqueue(CommandKind::kNext, 20);
  EXPECT_EQ(latest(CommandClass::kTransport).volume_percent, 0U);
  queue_.enqueue_device("device-a", 30);
  EXPECT_EQ(latest(CommandClass::kDevice).volume_percent, 0U);
}

TEST_F(CommandQueueTest, ANewerVolumeCommandSupersedesAQueuedOneWithItsOwnLevel) {
  ASSERT_EQ(queue_.enqueue_volume(70, 10).id, 1U);
  const CommandQueue::Accepted newer = queue_.enqueue_volume(0, 20);
  EXPECT_EQ(newer.id, 2U);
  EXPECT_EQ(newer.superseded_id, 1U);
  EXPECT_EQ(latest(CommandClass::kVolume).id, 2U);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 0U);
  ASSERT_EQ(next_id(), 2U);
  EXPECT_EQ(queue_.next()->volume_percent, 0U);
}

TEST_F(CommandQueueTest, AVolumeCommandInFlightKeepsItsLevelBehindANewerOne) {
  ASSERT_EQ(queue_.enqueue_volume(70, 10).id, 1U);
  queue_.sent();
  EXPECT_EQ(queue_.enqueue_volume(40, 20).superseded_id, 0U);
  ASSERT_NE(queue_.in_flight(), nullptr);
  EXPECT_EQ(queue_.in_flight()->id, 1U);
  EXPECT_EQ(queue_.in_flight()->volume_percent, 70U);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 40U);

  // The newer one keeps its level once the older one finishes.
  queue_.finished(std::nullopt);
  EXPECT_EQ(latest(CommandClass::kVolume).id, 2U);
  EXPECT_EQ(latest(CommandClass::kVolume).state, CommandState::kQueued);
  EXPECT_EQ(latest(CommandClass::kVolume).volume_percent, 40U);
  queue_.sent();
  EXPECT_EQ(queue_.in_flight()->volume_percent, 40U);
}

}  // namespace
}  // namespace picoloco::core
