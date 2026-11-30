#include "core/wifi_supervisor.hpp"

namespace picoloco::core {

void WifiSupervisor::join_started(std::uint64_t now_ms) {
  state_ = State::kJoining;
  deadline_ms_ = now_ms + kJoinTimeoutMs;
}

void WifiSupervisor::link_up() {
  state_ = State::kLinked;
  backoff_.reset();
}

void WifiSupervisor::disconnected(std::uint64_t now_ms, std::uint32_t random) {
  if (state_ != State::kJoining && state_ != State::kLinked) {
    return;
  }
  state_ = State::kWaiting;
  deadline_ms_ = now_ms + backoff_.next_delay_ms(random);
}

bool WifiSupervisor::tick(std::uint64_t now_ms, std::uint32_t random) {
  if (state_ == State::kJoining && now_ms >= deadline_ms_) {
    disconnected(now_ms, random);
    return false;
  }
  if (state_ != State::kWaiting || now_ms < deadline_ms_) {
    return false;
  }
  join_started(now_ms);
  return true;
}

}  // namespace picoloco::core
