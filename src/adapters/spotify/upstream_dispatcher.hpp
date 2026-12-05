#pragma once

#include <cstdint>

#include "adapters/spotify/bearer_header.hpp"
#include "adapters/spotify/token_endpoint.hpp"
#include "adapters/spotify/upstream_sender.hpp"
#include "core/player_reply.hpp"
#include "core/poller.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_scheduler.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/config_store.hpp"
#include "ports/config_writer.hpp"

namespace picoloco::adapters::spotify {

// Acts on the decisions of core::UpstreamScheduler, core::TokenManager and
// core::Poller (AD-4, AD-6, AD-3), and is the only code that sends upstream.
// It sends the token renewal when the scheduler says kRefresh, and the
// playback poll when it says kRequest or kReplay for a poll the poller wants.
// It finishes each from the sender's callback, by what is in flight, saves a
// rotated refresh token from the main loop, and prints one fixed line per
// outcome that needs one: never a token, the client ID or a body. The sender
// keeps it as the listener of each accepted request, so it must outlive the
// manager's connections. It holds the request secrets and the parsed reply,
// so it belongs in static storage.
class UpstreamDispatcher final : public UpstreamSender::Listener {
 public:
  // `store` supplies the client ID.
  UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                     core::TokenManager& tokens, core::Poller& poller,
                     const ports::ConfigStore& store, ports::ConfigWriter& writer,
                     const ports::Clock& clock);
  UpstreamDispatcher(const UpstreamDispatcher&) = delete;
  UpstreamDispatcher& operator=(const UpstreamDispatcher&) = delete;

  // Call from the main loop after each mg_mgr_poll(). Saves a rotated refresh
  // token when one is due, then, while `upstream_ready` (Wi-Fi is up and time
  // is trusted), sends whatever the scheduler says is next.
  void poll(bool upstream_ready);

  void on_response(const mg_http_message& response) override;
  void on_failure(UpstreamSender::Failure failure) override;

 private:
  enum class InFlight : std::uint8_t { kNone, kRefresh, kPoll };

  void send_refresh(std::uint64_t now_ms);
  void send_poll(std::uint64_t now_ms, bool replay);
  core::TokenManager::Renewal finish_refresh(const core::TokenManager::Reply& reply);
  void finish_poll(const mg_http_message& response);
  void fail_refresh(const char* reason);
  void fail_poll(const char* reason);

  UpstreamSender& sender_;
  core::UpstreamScheduler& scheduler_;
  core::TokenManager& tokens_;
  core::Poller& poller_;
  const ports::ConfigStore& store_;
  ports::ConfigWriter& writer_;
  const ports::Clock& clock_;
  InFlight in_flight_ = InFlight::kNone;
  // Hold the secrets of a request only until send() has copied it.
  RefreshBody body_{};
  BearerHeader header_{};
  // Refilled in place for each poll reply.
  core::PlayerReply reply_;
};

}  // namespace picoloco::adapters::spotify
