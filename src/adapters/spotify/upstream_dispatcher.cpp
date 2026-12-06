#include "adapters/spotify/upstream_dispatcher.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <string_view>
#include <utility>

#include "adapters/spotify/json_text.hpp"
#include "adapters/spotify/player_endpoint.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Answer = core::UpstreamScheduler::Answer;
using ApiError = core::ApiError;
using Command = core::CommandQueue::Command;
using DevicesKind = core::DevicesReply::Kind;
using Due = core::Poller::Due;
using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using Kind = core::PlayerReply::Kind;
using LogLevel = core::LogLevel;
using Next = core::UpstreamScheduler::Next;
using Outage = core::Poller::Outage;
using Renewal = core::TokenManager::Renewal;
using Reply = core::TokenManager::Reply;
using SendResult = UpstreamSender::SendResult;

constexpr int kOk = 200;
constexpr int kTooManyRequests = 429;
constexpr int kFirstServerError = 500;
constexpr int kLastServerError = 599;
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

// What a request that got no answer says (AD-5): no complete answer within
// the deadline is Spotify not responding, and a DNS, connect, TLS or
// connection failure is no internet path.
Outage outage_for(Failure failure) {
  return failure == Failure::kTimeout ? Outage::kSpotifyUnavailable : Outage::kOffline;
}

// Why `command` can no longer be sent against `model`, or none: a transfer
// needs its target listed and not restricted, a volume command an active
// device that is not restricted and whose volume can be set, and any other
// kind an active device that is not restricted (AD-4).
std::optional<ApiError> revalidate(const Command& command, const core::PlaybackModel& model) {
  switch (command.kind) {
    case core::CommandKind::kDevice:
      return core::check_transport_target(core::find_device(model, command.device_id.view()));
    case core::CommandKind::kVolume:
      return core::check_volume_target(core::active_device(model), model.volume());
    case core::CommandKind::kPlay:
    case core::CommandKind::kPause:
    case core::CommandKind::kNext:
    case core::CommandKind::kPrev:
      break;
  }
  return core::check_transport_target(core::active_device(model));
}

// The line's reason for a command that revalidate() refused with `error`.
const char* invalid_reason(core::CommandKind kind, ApiError error) {
  if (error == ApiError::kNoActiveDevice) {
    return kind == core::CommandKind::kDevice ? "device_gone" : "no_active_device";
  }
  return error == ApiError::kVolumeUnsupported ? "volume_unsupported" : "restricted_device";
}

}  // namespace

UpstreamDispatcher::UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                                       core::TokenManager& tokens, core::Poller& poller,
                                       core::CommandQueue& commands,
                                       const ports::ConfigStore& store,
                                       ports::ConfigWriter& writer, const ports::Clock& clock,
                                       ports::Log& log)
    : sender_(sender),
      scheduler_(scheduler),
      tokens_(tokens),
      poller_(poller),
      commands_(commands),
      store_(store),
      writer_(writer),
      clock_(clock),
      log_(log) {}

void UpstreamDispatcher::poll(bool upstream_ready) {
  save_if_due();
  const std::uint64_t now = clock_.now_ms();
  poller_.tick(now);
  expire_commands(now);
  // Nothing goes to Spotify while it has asked the Pico to slow down.
  if (!upstream_ready || poller_.rate_limit_pending(now)) {
    return;
  }
  const Due due = poller_.next_due(now);
  switch (scheduler_.next(now, commands_.waiting(), due != Due::kNone)) {
    case Next::kRefresh:
      send_refresh(now);
      break;
    case Next::kReplay:
      switch (held_) {
        case InFlight::kCommand:
          send_command(true);
          break;
        case InFlight::kDevices:
          send_devices(now, true);
          break;
        case InFlight::kNone:
        case InFlight::kRefresh:
        case InFlight::kPoll:
          send_poll(now, true);
          break;
      }
      break;
    case Next::kCommand:
      send_command(false);
      break;
    case Next::kPoll:
      if (due == Due::kDevices) {
        send_devices(now, false);
      } else {
        send_poll(now, false);
      }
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
    case InFlight::kDevices:
      finish_devices(response);
      break;
    case InFlight::kCommand:
      finish_command(response);
      break;
    case InFlight::kNone:
      break;
  }
}

void UpstreamDispatcher::on_failure(UpstreamSender::Failure failure) {
  const InFlight failed = std::exchange(in_flight_, InFlight::kNone);
  if (failed != InFlight::kNone) {
    poller_.upstream_failed(outage_for(failure), clock_.now_ms());
  }
  switch (failed) {
    case InFlight::kRefresh:
      fail_refresh(reason_for(failure));
      break;
    case InFlight::kPoll:
      scheduler_.request_failed();
      fail_poll(reason_for(failure));
      break;
    case InFlight::kDevices:
      scheduler_.request_failed();
      fail_devices(reason_for(failure));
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
  if (saved) {
    log_.write(LogLevel::kInfo, "refresh token saved");
  } else {
    log_.write(LogLevel::kError, "refresh token save failed");
  }
}

// Sent any later, a command could change playback after the console has
// said it didn't go through. That holds for one held for its replay too.
// While the rate-limit wait is pending, that wait is why it never went.
void UpstreamDispatcher::expire_commands(std::uint64_t now_ms) {
  const bool waiting = poller_.rate_limit_pending(now_ms);
  const ApiError error = waiting ? ApiError::kRateLimited : ApiError::kUpstreamTimeout;
  const char* reason = waiting ? "rate_limited" : "expired";
  for (const Command* queued = commands_.next();
       queued != nullptr && core::CommandQueue::overdue(*queued, now_ms);
       queued = commands_.next()) {
    fail_unsent(error, reason);
  }
  const Command* held = held_ == InFlight::kCommand ? commands_.in_flight() : nullptr;
  if (held != nullptr && core::CommandQueue::overdue(*held, now_ms)) {
    held_ = InFlight::kNone;
    scheduler_.drop_held();  // Its renewal may still finish, but no replay follows.
    fail_command(error, reason);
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
      poller_.upstream_failed(Outage::kOffline, now_ms);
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
      poller_.upstream_failed(Outage::kOffline, now_ms);
      fail_poll("connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: the poll stays due.
  }
}

void UpstreamDispatcher::send_devices(std::uint64_t now_ms, bool replay) {
  const std::string_view header = build_bearer_header(tokens_.access_token(), header_);
  const SendResult sent =
      header.empty() ? SendResult::kNoConnection
                     : sender_.send(Host::kApi, "GET", kDevicesTarget, header, {}, *this);
  header_.fill('\0');
  switch (sent) {
    case SendResult::kAccepted:
      scheduler_.request_sent();
      held_ = InFlight::kNone;
      if (!replay) {
        poller_.devices_sent(now_ms);  // A replay continues the poll already in flight.
      }
      in_flight_ = InFlight::kDevices;
      break;
    case SendResult::kNoConnection:
      scheduler_.request_sent();
      scheduler_.request_failed();
      held_ = InFlight::kNone;
      poller_.upstream_failed(Outage::kOffline, now_ms);
      fail_devices("connection");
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
  if (!replay) {
    // The target, the active device or its volume may have changed since
    // the command was accepted.
    const std::optional<ApiError> invalid = revalidate(*command, poller_.model());
    if (invalid) {
      fail(*invalid, invalid_reason(command->kind, *invalid));
      return;
    }
  }
  // Every kind has its request. Only a transfer has a body, the JSON that
  // names its target, and a volume command's target carries its level; a
  // replay builds the same request again.
  const bool transfer = command->kind == core::CommandKind::kDevice;
  TransportRequest request = transport_request(command->kind).value_or(TransportRequest{});
  std::string_view body;
  if (transfer) {
    request = TransportRequest{"PUT", kTransferTarget};
    body = build_transfer_body(command->device_id.view(), transfer_body_);
  } else if (command->kind == core::CommandKind::kVolume) {
    request = TransportRequest{"PUT", build_volume_target(command->volume_percent, volume_target_)};
  }
  const std::string_view header = build_bearer_header(
      tokens_.access_token(), header_, transfer ? kJsonContentType : std::string_view());
  const SendResult sent = header.empty() || request.target.empty() || (transfer && body.empty())
                              ? SendResult::kNoConnection
                              : sender_.send(Host::kApi, request.method, request.target,
                                             header, body, *this);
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
      poller_.upstream_failed(Outage::kOffline, clock_.now_ms());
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
      log_.write(LogLevel::kInfo, "spotify token renewed");
      break;
    case Renewal::kFailed:
      poller_.upstream_failed(Outage::kSpotifyUnavailable, now);
      if (http_status == kOk) {
        log_.write(LogLevel::kWarn, "spotify token renewal failed reason=unusable_reply");
      } else {
        log_.writef(LogLevel::kWarn, "spotify token renewal failed reason=http_%d", http_status);
      }
      break;
    case Renewal::kRateLimited:
      poller_.rate_limited(reply.retry_after_s, now, random_u32());
      log_.writef(LogLevel::kWarn, "spotify token renewal rate limited retry_after_s=%lu",
                  static_cast<unsigned long>(tokens_.retry_after_s()));
      break;
    case Renewal::kAuthExpired:
      log_.write(LogLevel::kError, "spotify authorization expired; reprovision the Pico");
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
  const std::uint64_t now = clock_.now_ms();
  poller_.poll_finished(reply_, now, random_u32());
  switch (reply_.kind) {
    case Kind::kPlayback:
    case Kind::kNoPlayback:
      break;
    case Kind::kRateLimited:
      log_.writef(LogLevel::kWarn, "spotify playback poll rate limited retry_after_s=%lu",
                  static_cast<unsigned long>(poller_.retry_after_s()));
      break;
    case Kind::kFailed:
      poller_.upstream_failed(Outage::kSpotifyUnavailable, now);
      if (status == kOk) {
        log_.write(LogLevel::kWarn, "spotify playback poll failed reason=unusable_reply");
      } else {
        log_.writef(LogLevel::kWarn, "spotify playback poll failed reason=http_%d", status);
      }
      break;
  }
}

void UpstreamDispatcher::finish_devices(const mg_http_message& response) {
  const int status = mg_http_status(&response);
  if (scheduler_.request_answered(status) == Answer::kAwaitRefresh) {
    held_ = InFlight::kDevices;
    return;  // Held for one renewal and one replay.
  }
  parse_devices_reply(response, devices_reply_);
  const std::uint64_t now = clock_.now_ms();
  poller_.devices_finished(devices_reply_, now, random_u32());
  switch (devices_reply_.kind) {
    case DevicesKind::kDevices:
      break;
    case DevicesKind::kRateLimited:
      log_.writef(LogLevel::kWarn, "spotify device poll rate limited retry_after_s=%lu",
                  static_cast<unsigned long>(poller_.retry_after_s()));
      break;
    case DevicesKind::kFailed:
      poller_.upstream_failed(Outage::kSpotifyUnavailable, now);
      if (status == kOk) {
        log_.write(LogLevel::kWarn, "spotify device poll failed reason=unusable_reply");
      } else {
        log_.writef(LogLevel::kWarn, "spotify device poll failed reason=http_%d", status);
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
  const std::uint64_t now = clock_.now_ms();
  if (!error) {
    commands_.finished(std::nullopt);
    // Spotify accepted it; only the polls can show whether playback changed.
    poller_.poll_now(now);
    return;
  }
  // A 429 holds everything for the shared wait, and a 5xx is Spotify
  // failing; any other refusal is about the command alone.
  if (status == kTooManyRequests) {
    poller_.rate_limited(retry_after_s(response), now, random_u32());
  } else if (status >= kFirstServerError && status <= kLastServerError) {
    poller_.upstream_failed(Outage::kSpotifyUnavailable, now);
  }
  std::array<char, kReasonCapacity> reason{};
  std::snprintf(reason.data(), reason.size(), "http_%d", status);
  fail_command(*error, reason.data());
}

// Runs after the renewal's own line. Unless it renewed, the scheduler dropped
// whatever it held: a held poll of either kind fails silently, since that
// line says why and the renewal reported its outage or its 429, and a held
// command logs its own line. Once authorization has expired, no queued
// command can ever be sent.
void UpstreamDispatcher::settle_renewal(Renewal renewal, std::uint64_t now_ms) {
  if (renewal != Renewal::kRenewed) {
    switch (std::exchange(held_, InFlight::kNone)) {
      case InFlight::kPoll:
        poller_.poll_failed(now_ms, random_u32());
        break;
      case InFlight::kDevices:
        poller_.devices_failed(now_ms, random_u32());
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
  log_.writef(LogLevel::kWarn, "spotify token renewal failed reason=%s", reason);
  settle_renewal(renewal, now);
}

void UpstreamDispatcher::fail_poll(const char* reason) {
  poller_.poll_failed(clock_.now_ms(), random_u32());
  log_.writef(LogLevel::kWarn, "spotify playback poll failed reason=%s", reason);
}

void UpstreamDispatcher::fail_devices(const char* reason) {
  poller_.devices_failed(clock_.now_ms(), random_u32());
  log_.writef(LogLevel::kWarn, "spotify device poll failed reason=%s", reason);
}

void UpstreamDispatcher::fail_command(ApiError error, const char* reason) {
  const Command* command = commands_.in_flight();
  if (command == nullptr) {
    return;
  }
  const core::CommandKind kind = command->kind;
  commands_.finished(error);
  log_command_failed(kind, reason);
}

void UpstreamDispatcher::fail_unsent(ApiError error, const char* reason) {
  const Command* command = commands_.next();
  if (command == nullptr) {
    return;
  }
  const core::CommandKind kind = command->kind;
  commands_.fail_next(error);
  log_command_failed(kind, reason);
}

void UpstreamDispatcher::log_command_failed(core::CommandKind kind, const char* reason) {
  const std::string_view name = core::to_string(kind);
  log_.writef(LogLevel::kWarn, "spotify %.*s command failed reason=%s",
              static_cast<int>(name.size()), name.data(), reason);
}

}  // namespace picoloco::adapters::spotify
