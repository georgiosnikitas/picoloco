#pragma once

#include "adapters/spotify/token_endpoint.hpp"
#include "adapters/spotify/upstream_sender.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_scheduler.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/config_store.hpp"
#include "ports/config_writer.hpp"

namespace picoloco::adapters::spotify {

// Acts on the renewal decisions of core::TokenManager and
// core::UpstreamScheduler (AD-6, AD-4). It sends the token request when the
// scheduler says kRefresh, finishes it from the sender's callback, saves a
// rotated refresh token from the main loop, and prints one fixed line per
// outcome: never a token, the client ID or a body. The sender keeps it as the
// listener of each accepted request, so it must outlive the manager's
// connections.
class UpstreamDispatcher final : public UpstreamSender::Listener {
 public:
  // `store` supplies the client ID.
  UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                     core::TokenManager& tokens, const ports::ConfigStore& store,
                     ports::ConfigWriter& writer, const ports::Clock& clock);
  UpstreamDispatcher(const UpstreamDispatcher&) = delete;
  UpstreamDispatcher& operator=(const UpstreamDispatcher&) = delete;

  // Call from the main loop after each mg_mgr_poll(). Saves a rotated refresh
  // token when one is due, then sends a due renewal while `upstream_ready`
  // (Wi-Fi is up and time is trusted).
  void poll(bool upstream_ready);

  void on_response(const mg_http_message& response) override;
  void on_failure(UpstreamSender::Failure failure) override;

 private:
  void fail(const char* reason);

  UpstreamSender& sender_;
  core::UpstreamScheduler& scheduler_;
  core::TokenManager& tokens_;
  const ports::ConfigStore& store_;
  ports::ConfigWriter& writer_;
  const ports::Clock& clock_;
  // Holds the secrets of a request only until send() has copied it.
  RefreshBody body_{};
};

}  // namespace picoloco::adapters::spotify
