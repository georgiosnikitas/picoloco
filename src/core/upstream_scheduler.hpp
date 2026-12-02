#pragma once

#include <cstdint>

#include "core/token_manager.hpp"

namespace picoloco::core {

// Orders upstream work (AD-4): at most one request in flight, a due token
// renewal before anything else, and for an API request whose first attempt
// gets a 401, one renewal and then one replay of that request.
class UpstreamScheduler {
 public:
  enum class Next : std::uint8_t {
    kWait,     // Send nothing now.
    kRefresh,  // Send the token renewal.
    kReplay,   // Send the held request again.
    kRequest,  // Send the waiting request.
  };

  enum class Answer : std::uint8_t {
    kDone,          // The request is finished.
    kAwaitRefresh,  // Held for a replay after the renewal.
  };

  explicit UpstreamScheduler(TokenManager& tokens);
  UpstreamScheduler(const UpstreamScheduler&) = delete;
  UpstreamScheduler& operator=(const UpstreamScheduler&) = delete;

  // What to send at `now_ms`, given whether an API request is waiting.
  [[nodiscard]] Next next(std::uint64_t now_ms, bool request_waiting) const;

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

 private:
  TokenManager& tokens_;
  bool in_flight_ = false;
  bool holding_ = false;
  bool replaying_ = false;
};

}  // namespace picoloco::core
