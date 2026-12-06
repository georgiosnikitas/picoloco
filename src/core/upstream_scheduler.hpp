#pragma once

#include <cstdint>

#include "core/token_manager.hpp"

namespace picoloco::core {

// Orders upstream work (AD-4): at most one request in flight; a due token
// renewal first, then the replay of a held request, then a waiting command,
// then a due poll. An API request, command or poll, whose first attempt gets
// a 401 gets one renewal and then one replay.
class UpstreamScheduler {
 public:
  enum class Next : std::uint8_t {
    kWait,     // Send nothing now.
    kRefresh,  // Send the token renewal.
    kReplay,   // Send the held request again.
    kCommand,  // Send the oldest waiting command.
    kPoll,     // Send a due poll, of either kind.
  };

  enum class Answer : std::uint8_t {
    kDone,          // The request is finished.
    kAwaitRefresh,  // Held for a replay after the renewal.
  };

  explicit UpstreamScheduler(TokenManager& tokens);
  UpstreamScheduler(const UpstreamScheduler&) = delete;
  UpstreamScheduler& operator=(const UpstreamScheduler&) = delete;

  // What to send at `now_ms`, given whether a command waits and whether a
  // poll of either kind is due. The first that applies: kWait while something
  // is in flight or authorization has expired; kRefresh when a renewal is
  // due; kWait while not authorized; kReplay while a request is held;
  // kCommand; kPoll; kWait.
  [[nodiscard]] Next next(std::uint64_t now_ms, bool command_waiting, bool poll_due) const;

  // The renewal went out at `now_ms`; it is in flight until refresh_finished().
  void refresh_sent(std::uint64_t now_ms);

  // Ends the renewal in flight through TokenManager::refresh_finished(). Unless
  // it renewed, a held request is dropped without a replay.
  TokenManager::Renewal refresh_finished(const TokenManager::Reply& reply, std::uint64_t now_ms,
                                         std::uint32_t random);

  // A request went out; while one is held, this is its replay.
  void request_sent();

  // The request in flight ended without an HTTP response.
  void request_failed();

  // The request in flight got `http_status`. A 401 on its first attempt drops
  // the access token and holds the request for one replay.
  [[nodiscard]] Answer request_answered(int http_status);

  // True while a request that got a 401 waits for its replay.
  bool holding() const { return holding_; }

  // Gives up the held request's replay, e.g. once it is too late to send.
  void drop_held() { holding_ = false; }

 private:
  TokenManager& tokens_;
  bool in_flight_ = false;
  bool holding_ = false;
  bool replaying_ = false;
};

}  // namespace picoloco::core
