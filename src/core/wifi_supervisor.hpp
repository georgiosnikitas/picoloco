#pragma once

#include <cstdint>

#include "core/backoff.hpp"

namespace picoloco::core {

// Decides when to rejoin Wi-Fi (AD-11). A lost link, a failed join and a join
// that produced no link within 30 s each wait a Backoff delay before the next
// join. A link resets the backoff. The caller reports driver events and calls
// tick() from the stack's 1 s timer, so rejoins stay event-driven.
class WifiSupervisor {
 public:
  static constexpr std::uint64_t kJoinTimeoutMs = 30000;

  // A join was started.
  void join_started(std::uint64_t now_ms);

  // The link came up.
  void link_up();

  // The link was lost or the join failed; ignored when neither a join nor a
  // link was in progress (a rejoin is then already scheduled).
  void disconnected(std::uint64_t now_ms, std::uint32_t random);

  // Applies the join timeout. True when a rejoin is due; it then counts as
  // started, so the caller starts it and reports disconnected() if it could
  // not, which waits the next Backoff delay.
  [[nodiscard]] bool tick(std::uint64_t now_ms, std::uint32_t random);

 private:
  enum class State : std::uint8_t { kIdle, kJoining, kLinked, kWaiting };

  Backoff backoff_;
  State state_ = State::kIdle;
  // The join timeout while joining; the rejoin time while waiting.
  std::uint64_t deadline_ms_ = 0;
};

}  // namespace picoloco::core
