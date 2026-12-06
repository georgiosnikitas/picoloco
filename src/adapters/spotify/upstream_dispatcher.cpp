#include "adapters/spotify/upstream_dispatcher.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <string_view>
#include <utility>

#include "adapters/spotify/player_endpoint.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Answer = core::UpstreamScheduler::Answer;
using ApiError = core::ApiError;
using Command = core::CommandQueue::Command;
using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using Kind = core::PlayerReply::Kind;
using Next = core::UpstreamScheduler::Next;
using Renewal = core::TokenManager::Renewal;
using Reply = core::TokenManager::Reply;
using SendResult = UpstreamSender::SendResult;

constexpr int kOk = 200;
// Fits "http_" and any int.
constexpr std::size_t kReasonCapacity = 24;

std::uint32_t random_u32() {
  std::uint32_t value = 0;
  mg_random(&value, sizeof(value));
  return value;
}

const char* reason_for(Failure failure) {
  return failure == Failure::kTimeout ? "timeout" : "connection";
}

// The only line a command prints; one that succeeds prints nothing.
void print_command_failed(core::CommandKind kind, const char* reason) {
  const std::string_view name = core::to_string(kind);
  std::printf("picoloco: spotify %.*s command failed reason=%s\n", static_cast<int>(name.size()),
              name.data(), reason);
}

}  // namespace

UpstreamDispatcher::UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                                       core::TokenManager& tokens, core::Poller& poller,
                                       core::CommandQueue& commands,
                                       const ports::ConfigStore& store,
                                       ports::ConfigWriter& writer, const ports::Clock& clock)
    : sender_(sender),
      scheduler_(scheduler),
      tokens_(tokens),
      poller_(poller),
      commands_(commands),
      store_(store),
      writer_(writer),
      clock_(clock) {}

void UpstreamDispatcher::poll(bool upstream_ready) {
  save_if_due();
  const std::uint64_t now = clock_.now_ms();
  expire_commands(now);
  if (!upstream_ready) {
    return;
  }
  switch (scheduler_.next(now, commands_.waiting(), poller_.poll_due(now))) {
    case Next::kRefresh:
      send_refresh(now);
      break;
    case Next::kReplay:
      if (held_ == InFlight::kCommand) {
        send_command(true);
      } else {
        send_poll(now, true);
      }
      break;
    case Next::kCommand:
      send_command(false);
      break;
    case Next::kPoll:
      send_poll(now, false);
      break;
    case Next::kWait:
      break;
  }
}

void UpstreamDispatcher::on_response(const mg_http_message& response) {
  switch (std::exchange(in_flight_, InFlight::kNone)) {
    case InFlight::kRefresh:
      finish_refresh(parse_token_reply(response), mg_http_status(&response));
      break;
    case InFlight::kPoll:
      finish_poll(response);
      break;
    case InFlight::kCommand:
      finish_command(response);
      break;
    case InFlight::kNone:
      break;
  }
}

void UpstreamDispatcher::on_failure(UpstreamSender::Failure failure) {
  switch (std::exchange(in_flight_, InFlight::kNone)) {
    case InFlight::kRefresh:
      fail_refresh(reason_for(failure));
      break;
    case InFlight::kPoll:
      scheduler_.request_failed();
      fail_poll(reason_for(failure));
      break;
    case InFlight::kCommand:
      scheduler_.request_failed();
      fail_command(failure == Failure::kTimeout ? ApiError::kUpstreamTimeout : ApiError::kOffline,
                   reason_for(failure));
      break;
    case InFlight::kNone:
      break;
  }
}

// Saving runs here, never in a callback: it erases and programs flash.
void UpstreamDispatcher::save_if_due() {
  if (!tokens_.persist_due()) {
    return;
  }
  const bool saved = writer_.persist_refresh_token(tokens_.refresh_token());
  tokens_.persist_finished(saved);
  std::printf("picoloco: refresh token %s\n", saved ? "saved" : "save failed");
}

// Sent any later, a command could change playback after the console has
// said it didn't go through. That holds for one held for its replay too.
void UpstreamDispatcher::expire_commands(std::uint64_t now_ms) {
  for (const Command* queued = commands_.next();
       queued != nullptr && core::CommandQueue::overdue(*queued, now_ms);
       queued = commands_.next()) {
    fail_unsent(ApiError::kUpstreamTimeout, "expired");
  }
  const Command* held = held_ == InFlight::kCommand ? commands_.in_flight() : nullptr;
  if (held != nullptr && core::CommandQueue::overdue(*held, now_ms)) {
    held_ = InFlight::kNone;
    scheduler_.drop_held();  // Its renewal may still finish, but no replay follows.
    fail_command(ApiError::kUpstreamTimeout, "expired");
  }
}

void UpstreamDispatcher::send_refresh(std::uint64_t now_ms) {
  const std::string_view body =
      build_refresh_body(store_.config().client_id, tokens_.refresh_token(), body_);
  const SendResult sent =
      body.empty() ? SendResult::kNoConnection
                   : sender_.send(Host::kAccounts, "POST", kTokenTarget, kFormHeader, body, *this);
  body_.fill('\0');
  switch (sent) {
    case SendResult::kAccepted:
      scheduler_.refresh_sent(now_ms);
      in_flight_ = InFlight::kRefresh;
      break;
    case SendResult::kNoConnection:
      scheduler_.refresh_sent(now_ms);
      fail_refresh("connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: a later poll sends it.
  }
}

void UpstreamDispatcher::send_poll(std::uint64_t now_ms, bool replay) {
  const std::string_view header = build_bearer_header(tokens_.access_token(), header_);
  const SendResult sent =
      header.empty() ? SendResult::kNoConnection
                     : sender_.send(Host::kApi, "GET", kPlayerTarget, header, {}, *this);
  header_.fill('\0');
  switch (sent) {
    case SendResult::kAccepted:
      scheduler_.request_sent();
      held_ = InFlight::kNone;
      if (!replay) {
        poller_.poll_sent(now_ms);  // A replay continues the poll already in flight.
      }
      in_flight_ = InFlight::kPoll;
      break;
    case SendResult::kNoConnection:
      scheduler_.request_sent();
      scheduler_.request_failed();
      held_ = InFlight::kNone;
      fail_poll("connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: the poll stays due.
  }
}

void UpstreamDispatcher::send_command(bool replay) {
  const Command* command = replay ? commands_.in_flight() : commands_.next();
  if (command == nullptr) {
    return;
  }
  // A replay ends the command in flight; a first attempt fails it unsent.
  const auto fail = [this, replay](ApiError error, const char* reason) {
    if (replay) {
      fail_command(error, reason);
    } else {
      fail_unsent(error, reason);
    }
  };
  const std::optional<TransportRequest> request = transport_request(command->kind);
  if (!request) {
    fail(ApiError::kUpstreamRejected, "unsupported");
    return;
  }
  if (!replay) {
    // The active device may have changed since the command was accepted.
    const std::optional<ApiError> invalid =
        core::check_transport_target(core::active_device(poller_.model()));
    if (invalid) {
      fail(*invalid,
           *invalid == ApiError::kNoActiveDevice ? "no_active_device" : "restricted_device");
      return;
    }
  }
  const std::string_view header = build_bearer_header(tokens_.access_token(), header_);
  const SendResult sent =
      header.empty()
          ? SendResult::kNoConnection
          : sender_.send(Host::kApi, request->method, request->target, header, {}, *this);
  header_.fill('\0');
  switch (sent) {
    case SendResult::kAccepted:
      scheduler_.request_sent();
      held_ = InFlight::kNone;
      if (!replay) {
        commands_.sent();  // A replay continues the command already in flight.
      }
      in_flight_ = InFlight::kCommand;
      break;
    case SendResult::kNoConnection:
      scheduler_.request_sent();
      scheduler_.request_failed();
      held_ = InFlight::kNone;
      fail(ApiError::kOffline, "connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: it stays queued, or held, and its deadline runs on.
  }
}

void UpstreamDispatcher::finish_refresh(const Reply& reply, int http_status) {
  const std::uint64_t now = clock_.now_ms();
  const Renewal renewal = scheduler_.refresh_finished(reply, now, random_u32());
  switch (renewal) {
    case Renewal::kRenewed:
      std::printf("picoloco: spotify token renewed\n");
      break;
    case Renewal::kFailed:
      if (http_status == kOk) {
        std::printf("picoloco: spotify token renewal failed reason=unusable_reply\n");
      } else {
        std::printf("picoloco: spotify token renewal failed reason=http_%d\n", http_status);
      }
      break;
    case Renewal::kRateLimited:
      std::printf("picoloco: spotify token renewal rate limited retry_after_s=%lu\n",
                  static_cast<unsigned long>(tokens_.retry_after_s()));
      break;
    case Renewal::kAuthExpired:
      std::printf("picoloco: spotify authorization expired; reprovision the Pico\n");
      break;
  }
  settle_renewal(renewal, now);
}

void UpstreamDispatcher::finish_poll(const mg_http_message& response) {
  const int status = mg_http_status(&response);
  if (scheduler_.request_answered(status) == Answer::kAwaitRefresh) {
    held_ = InFlight::kPoll;
    return;  // Held for one renewal and one replay.
  }
  parse_player_reply(response, reply_);
  poller_.poll_finished(reply_, clock_.now_ms(), random_u32());
  switch (reply_.kind) {
    case Kind::kPlayback:
    case Kind::kNoPlayback:
      break;
    case Kind::kRateLimited:
      std::printf("picoloco: spotify playback poll rate limited retry_after_s=%lu\n",
                  static_cast<unsigned long>(poller_.retry_after_s()));
      break;
    case Kind::kFailed:
      if (status == kOk) {
        std::printf("picoloco: spotify playback poll failed reason=unusable_reply\n");
      } else {
        std::printf("picoloco: spotify playback poll failed reason=http_%d\n", status);
      }
      break;
  }
}

void UpstreamDispatcher::finish_command(const mg_http_message& response) {
  const int status = mg_http_status(&response);
  if (scheduler_.request_answered(status) == Answer::kAwaitRefresh) {
    held_ = InFlight::kCommand;
    return;  // Held for one renewal and one replay.
  }
  const std::optional<ApiError> error = command_reply_error(status);
  if (!error) {
    commands_.finished(std::nullopt);
    // Spotify accepted it; only a poll can show whether playback changed.
    poller_.poll_now(clock_.now_ms());
    return;
  }
  std::array<char, kReasonCapacity> reason{};
  std::snprintf(reason.data(), reason.size(), "http_%d", status);
  fail_command(*error, reason.data());
}

// Runs after the renewal's own line. Unless it renewed, the scheduler dropped
// whatever it held: a held poll fails silently, since that line says why, and
// a held command prints its own line. Once authorization has expired, no
// queued command can ever be sent.
void UpstreamDispatcher::settle_renewal(Renewal renewal, std::uint64_t now_ms) {
  if (renewal != Renewal::kRenewed) {
    switch (std::exchange(held_, InFlight::kNone)) {
      case InFlight::kPoll:
        poller_.poll_failed(now_ms, random_u32());
        break;
      case InFlight::kCommand:
        if (renewal == Renewal::kAuthExpired) {
          fail_command(ApiError::kAuthExpired, "auth_expired");
        } else {
          fail_command(renewal == Renewal::kRateLimited ? ApiError::kRateLimited
                                                        : ApiError::kUpstreamRejected,
                       "renewal_failed");
        }
        break;
      case InFlight::kNone:
      case InFlight::kRefresh:
        break;
    }
  }
  if (renewal == Renewal::kAuthExpired) {
    poller_.authorization_expired();
    while (commands_.waiting()) {
      fail_unsent(ApiError::kAuthExpired, "auth_expired");
    }
  }
}

void UpstreamDispatcher::fail_refresh(const char* reason) {
  const std::uint64_t now = clock_.now_ms();
  const Renewal renewal = scheduler_.refresh_finished(Reply{}, now, random_u32());
  std::printf("picoloco: spotify token renewal failed reason=%s\n", reason);
  settle_renewal(renewal, now);
}

void UpstreamDispatcher::fail_poll(const char* reason) {
  poller_.poll_failed(clock_.now_ms(), random_u32());
  std::printf("picoloco: spotify playback poll failed reason=%s\n", reason);
}

void UpstreamDispatcher::fail_command(ApiError error, const char* reason) {
  const Command* command = commands_.in_flight();
  if (command == nullptr) {
    return;
  }
  const core::CommandKind kind = command->kind;
  commands_.finished(error);
  print_command_failed(kind, reason);
}

void UpstreamDispatcher::fail_unsent(ApiError error, const char* reason) {
  const Command* command = commands_.next();
  if (command == nullptr) {
    return;
  }
  const core::CommandKind kind = command->kind;
  commands_.fail_next(error);
  print_command_failed(kind, reason);
}

}  // namespace picoloco::adapters::spotify
