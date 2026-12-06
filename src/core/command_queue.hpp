#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/command.hpp"
#include "core/fixed_string.hpp"
#include "core/playback_model.hpp"

namespace picoloco::core {

// AD-4's command queue: at most one pending command per class, the latest
// wins, and one that was sent is never cancelled. Each class keeps its latest
// command, the queued one whenever one is queued, until a newer one replaces
// it; the command in flight is kept apart, so a newer one can wait behind
// it. A device command carries its target's ID with it, and a volume command
// its level. IDs come from one counter for every class and start at 1 each
// boot. It decides nothing about sending: the dispatcher asks it what is next
// and reports each outcome. It lives in static storage.
class CommandQueue {
 public:
  // A command not sent within this long of its acceptance fails with
  // UPSTREAM_TIMEOUT instead of changing playback late.
  static constexpr std::uint64_t kSendDeadlineMs = 5000;

  struct Command {
    std::uint32_t id = 0;
    CommandKind kind = CommandKind::kPlay;
    CommandState state = CommandState::kQueued;
    // Set once it failed.
    std::optional<ApiError> error;
    std::uint64_t accepted_ms = 0;
    // A device command's target; empty for every other kind.
    FixedString<PlaybackModel::kDeviceIdCapacity> device_id;
    // A volume command's level, 0 to 100; 0 for every other kind.
    std::uint8_t volume_percent = 0;
  };

  struct Accepted {
    std::uint32_t id = 0;
    // The queued command this one superseded, which is never sent; 0 when
    // nothing was replaced.
    std::uint32_t superseded_id = 0;
  };

  CommandQueue() = default;
  CommandQueue(const CommandQueue&) = delete;
  CommandQueue& operator=(const CommandQueue&) = delete;

  // Queues a command accepted at `now_ms` as the latest of its class. A
  // queued command of that class is dropped unsent and reported as
  // Accepted::superseded_id; one in flight finishes all the same.
  Accepted enqueue(CommandKind kind, std::uint64_t now_ms);

  // enqueue() for a device command that moves playback to `device_id`.
  Accepted enqueue_device(std::string_view device_id, std::uint64_t now_ms);

  // enqueue() for a volume command that sets the active device's volume to
  // `percent`, which the caller has checked is at most 100.
  Accepted enqueue_volume(std::uint8_t percent, std::uint64_t now_ms);

  // The latest command of `command_class`, or nullptr before its first.
  const Command* latest(CommandClass command_class) const;

  // The oldest queued command of any class, or nullptr when none waits.
  const Command* next() const;
  bool waiting() const { return next() != nullptr; }

  // The command sent and not yet finished, or nullptr.
  const Command* in_flight() const;

  // next() was sent: it is in flight until finished(). Nothing happens when
  // none waits or one is already in flight.
  void sent();

  // Ends the command in flight: done without `error`, else failed with it.
  // Its class's latest command shows the result only while it is still that
  // command.
  void finished(std::optional<ApiError> error);

  // Fails next() with `error` without sending it.
  void fail_next(ApiError error);

  // True once `command` has waited kSendDeadlineMs since its acceptance.
  static bool overdue(const Command& command, std::uint64_t now_ms) {
    return now_ms >= command.accepted_ms + kSendDeadlineMs;
  }

  // Goes up with every change above.
  std::uint32_t revision() const { return revision_; }

 private:
  std::optional<Command>& slot(CommandClass command_class) {
    return latest_[static_cast<std::size_t>(command_class)];
  }

  std::array<std::optional<Command>, kCommandClassCount> latest_{};
  std::optional<Command> in_flight_;
  std::uint32_t next_id_ = 1;
  std::uint32_t revision_ = 0;
};

}  // namespace picoloco::core
