#include "core/command_queue.hpp"

namespace picoloco::core {

CommandQueue::Accepted CommandQueue::enqueue(CommandKind kind, std::uint64_t now_ms) {
  std::optional<Command>& latest = slot(class_of(kind));
  Accepted accepted;
  if (latest && latest->state == CommandState::kQueued) {
    accepted.superseded_id = latest->id;  // Replaced before it was sent.
  }
  accepted.id = next_id_++;
  // Built in place: a Command is too big to copy through the stack.
  Command& command = latest.emplace();
  command.id = accepted.id;
  command.kind = kind;
  command.accepted_ms = now_ms;
  ++revision_;
  return accepted;
}

CommandQueue::Accepted CommandQueue::enqueue_device(std::string_view device_id,
                                                    std::uint64_t now_ms) {
  const Accepted accepted = enqueue(CommandKind::kDevice, now_ms);
  // An ID that does not fit is cut, and then names no listed device.
  static_cast<void>(slot(CommandClass::kDevice)->device_id.assign(device_id));
  return accepted;
}

CommandQueue::Accepted CommandQueue::enqueue_volume(std::uint8_t percent, std::uint64_t now_ms) {
  const Accepted accepted = enqueue(CommandKind::kVolume, now_ms);
  slot(CommandClass::kVolume)->volume_percent = percent;
  return accepted;
}

const CommandQueue::Command* CommandQueue::latest(CommandClass command_class) const {
  const std::optional<Command>& latest = latest_[static_cast<std::size_t>(command_class)];
  return latest ? &*latest : nullptr;
}

const CommandQueue::Command* CommandQueue::next() const {
  const Command* oldest = nullptr;
  for (const std::optional<Command>& latest : latest_) {
    if (latest && latest->state == CommandState::kQueued &&
        (oldest == nullptr || latest->id < oldest->id)) {
      oldest = &*latest;
    }
  }
  return oldest;
}

const CommandQueue::Command* CommandQueue::in_flight() const {
  return in_flight_ ? &*in_flight_ : nullptr;
}

void CommandQueue::sent() {
  const Command* queued = next();
  if (queued == nullptr || in_flight_) {
    return;
  }
  std::optional<Command>& latest = slot(class_of(queued->kind));
  latest->state = CommandState::kSent;
  in_flight_ = latest;
  ++revision_;
}

void CommandQueue::finished(std::optional<ApiError> error) {
  if (!in_flight_) {
    return;
  }
  in_flight_->state = error ? CommandState::kFailed : CommandState::kDone;
  in_flight_->error = error;
  std::optional<Command>& latest = slot(class_of(in_flight_->kind));
  if (latest && latest->id == in_flight_->id) {
    latest = in_flight_;
  }
  in_flight_.reset();
  ++revision_;
}

void CommandQueue::fail_next(ApiError error) {
  const Command* queued = next();
  if (queued == nullptr) {
    return;
  }
  std::optional<Command>& latest = slot(class_of(queued->kind));
  latest->state = CommandState::kFailed;
  latest->error = error;
  ++revision_;
}

}  // namespace picoloco::core
