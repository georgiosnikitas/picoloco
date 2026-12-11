#pragma once

#include <cstdint>

#include "adapters/spotify/bearer_header.hpp"
#include "adapters/spotify/player_endpoint.hpp"
#include "adapters/spotify/token_endpoint.hpp"
#include "adapters/spotify/upstream_sender.hpp"
#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/devices_reply.hpp"
#include "core/player_reply.hpp"
#include "core/poller.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_scheduler.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/config_store.hpp"
#include "ports/config_writer.hpp"
#include "ports/log.hpp"

namespace picoloco::adapters::spotify {

// Acts on the decisions of core::UpstreamScheduler, core::TokenManager,
// core::CommandQueue and core::Poller (AD-4, AD-6, AD-3), and is the only
// code that sends upstream. It sends the token renewal when the scheduler
// says kRefresh, the oldest queued command when it says kCommand, the poll
// the poller says is next, the device poll before the playback poll, when it
// says kPoll, and whichever request it holds when it says kReplay. A command
// is revalidated against the model before its first send and fails, unsent,
// once it has waited 5 s since its acceptance, even while held for its
// replay; a device command is sent as a transfer to its target, and a volume
// command as a volume PUT with its level, so every kind has a request. A
// command Spotify accepts requests both polls early; the poller enforces a
// 2.5 s minimum gap between sends of each kind. It finishes each request from
// the sender's callback, by what is in flight, saves a rotated
// refresh token from the main loop, and logs one fixed line per outcome that
// needs one: never a token, the client ID or a body.
//
// It classifies and the poller decides (AD-5, AD-11). It reports each failed
// request's outage to the poller once, where its outcome is known: offline
// for a request that got no answer through a lost connection or could not be
// sent, and spotify_unavailable for one that timed out, any 5xx, and any
// other answer a renewal or a poll cannot use; a command's other refusals,
// and a 401 that leads to a replay, report nothing. Every 429, to any
// request, starts the poller's shared rate-limit wait. While that wait is
// pending it sends nothing at all, and a command whose deadline passes
// meanwhile fails RATE_LIMITED.
//
// The sender keeps it as the listener of each accepted request, so it must
// outlive the manager's connections. It holds the request secrets, the
// transfer body, the volume target and the parsed replies, so it belongs in
// static storage.
class UpstreamDispatcher final : public UpstreamSender::Listener {
 public:
  // `store` supplies the client ID.
  UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                     core::TokenManager& tokens, core::Poller& poller,
                     core::CommandQueue& commands, const ports::ConfigStore& store,
                     ports::ConfigWriter& writer, const ports::Clock& clock, ports::Log& log);
  UpstreamDispatcher(const UpstreamDispatcher&) = delete;
  UpstreamDispatcher& operator=(const UpstreamDispatcher&) = delete;

  // Call from the main loop after each mg_mgr_poll(). Saves a rotated refresh
  // token when one is due, has the poller republish its status and fails
  // overdue commands, then, while `upstream_ready` (Wi-Fi is up and time is
  // trusted) and no rate-limit wait is pending, sends whatever the scheduler
  // says is next.
  void poll(bool upstream_ready);

  void on_response(const mg_http_message& response) override;
  void on_failure(UpstreamSender::Failure failure) override;

 private:
  enum class InFlight : std::uint8_t { kNone, kRefresh, kPoll, kDevices, kCommand };

  void save_if_due();
  void expire_commands(std::uint64_t now_ms);
  void send_refresh(std::uint64_t now_ms);
  void send_poll(std::uint64_t now_ms, bool replay);
  void send_devices(std::uint64_t now_ms, bool replay);
  void send_command(bool replay);
  void finish_refresh(const core::TokenManager::Reply& reply, int http_status);
  void finish_poll(const mg_http_message& response);
  void finish_devices(const mg_http_message& response);
  void finish_command(const mg_http_message& response);
  void settle_renewal(core::TokenManager::Renewal renewal, std::uint64_t now_ms);
  void fail_refresh(const char* reason);
  void fail_poll(const char* reason);
  void fail_devices(const char* reason);
  // Ends the command in flight, or held, as failed with `error`.
  void fail_command(core::ApiError error, const char* reason);
  // Fails the oldest queued command with `error` without sending it.
  void fail_unsent(core::ApiError error, const char* reason);
  // The only line a command logs; one that succeeds logs nothing.
  void log_command_failed(core::CommandKind kind, const char* reason);

  UpstreamSender& sender_;
  core::UpstreamScheduler& scheduler_;
  core::TokenManager& tokens_;
  core::Poller& poller_;
  core::CommandQueue& commands_;
  const ports::ConfigStore& store_;
  ports::ConfigWriter& writer_;
  const ports::Clock& clock_;
  ports::Log& log_;
  InFlight in_flight_ = InFlight::kNone;
  // What the scheduler holds for a replay after a 401: kNone, kPoll,
  // kDevices or kCommand.
  InFlight held_ = InFlight::kNone;
  // Hold the secrets of a request only until send() has copied it.
  RefreshBody body_{};
  BearerHeader header_{};
  // The body of the last transfer.
  TransferBody transfer_body_{};
  // The target of the last volume command.
  VolumeTarget volume_target_{};
  // Refilled in place for each poll reply of its kind.
  core::PlayerReply reply_;
  core::DevicesReply devices_reply_;
};

}  // namespace picoloco::adapters::spotify
