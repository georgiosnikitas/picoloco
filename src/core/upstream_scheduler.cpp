#include "core/upstream_scheduler.hpp"

#include <utility>

namespace picoloco::core {
namespace {

constexpr int kUnauthorized = 401;

}  // namespace

UpstreamScheduler::UpstreamScheduler(TokenManager& tokens) : tokens_(tokens) {}

UpstreamScheduler::Next UpstreamScheduler::next(std::uint64_t now_ms, bool command_waiting,
                                                bool poll_due) const {
  if (in_flight_ || tokens_.auth_expired()) {
    return Next::kWait;
  }
  if (tokens_.refresh_due(now_ms)) {
    return Next::kRefresh;
  }
  if (!tokens_.authorized(now_ms)) {
    return Next::kWait;
  }
  if (holding_) {
    return Next::kReplay;
  }
  if (command_waiting) {
    return Next::kCommand;
  }
  return poll_due ? Next::kPoll : Next::kWait;
}

void UpstreamScheduler::refresh_sent(std::uint64_t now_ms) {
  in_flight_ = true;
  tokens_.refresh_started(now_ms);
}

TokenManager::Renewal UpstreamScheduler::refresh_finished(const TokenManager::Reply& reply,
                                                          std::uint64_t now_ms,
                                                          std::uint32_t random) {
  in_flight_ = false;
  const TokenManager::Renewal renewal = tokens_.refresh_finished(reply, now_ms, random);
  if (renewal != TokenManager::Renewal::kRenewed) {
    holding_ = false;
  }
  return renewal;
}

void UpstreamScheduler::request_sent() {
  in_flight_ = true;
  replaying_ = std::exchange(holding_, false);
}

void UpstreamScheduler::request_failed() {
  in_flight_ = false;
  replaying_ = false;
}

UpstreamScheduler::Answer UpstreamScheduler::request_answered(int http_status) {
  in_flight_ = false;
  const bool replay = std::exchange(replaying_, false);
  if (http_status != kUnauthorized || replay) {
    return Answer::kDone;
  }
  holding_ = true;
  tokens_.access_token_rejected();
  return Answer::kAwaitRefresh;
}

}  // namespace picoloco::core
