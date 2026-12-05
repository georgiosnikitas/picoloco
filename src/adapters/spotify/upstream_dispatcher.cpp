#include "adapters/spotify/upstream_dispatcher.hpp"

#include <cstdio>
#include <string_view>
#include <utility>

#include "adapters/spotify/player_endpoint.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Answer = core::UpstreamScheduler::Answer;
using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using Kind = core::PlayerReply::Kind;
using Next = core::UpstreamScheduler::Next;
using Renewal = core::TokenManager::Renewal;
using Reply = core::TokenManager::Reply;
using SendResult = UpstreamSender::SendResult;

constexpr int kOk = 200;

std::uint32_t random_u32() {
  std::uint32_t value = 0;
  mg_random(&value, sizeof(value));
  return value;
}

const char* reason_for(Failure failure) {
  return failure == Failure::kTimeout ? "timeout" : "connection";
}

}  // namespace

UpstreamDispatcher::UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                                       core::TokenManager& tokens, core::Poller& poller,
                                       const ports::ConfigStore& store,
                                       ports::ConfigWriter& writer, const ports::Clock& clock)
    : sender_(sender),
      scheduler_(scheduler),
      tokens_(tokens),
      poller_(poller),
      store_(store),
      writer_(writer),
      clock_(clock) {}

void UpstreamDispatcher::poll(bool upstream_ready) {
  // Saving runs here, never in a callback: it erases and programs flash.
  if (tokens_.persist_due()) {
    const bool saved = writer_.persist_refresh_token(tokens_.refresh_token());
    tokens_.persist_finished(saved);
    std::printf("picoloco: refresh token %s\n", saved ? "saved" : "save failed");
  }
  if (!upstream_ready) {
    return;
  }
  const std::uint64_t now = clock_.now_ms();
  switch (scheduler_.next(now, poller_.poll_due(now))) {
    case Next::kRefresh:
      send_refresh(now);
      break;
    case Next::kRequest:
      send_poll(now, false);
      break;
    case Next::kReplay:
      send_poll(now, true);  // Polls are the only API requests so far.
      break;
    case Next::kWait:
      break;
  }
}

void UpstreamDispatcher::on_response(const mg_http_message& response) {
  switch (std::exchange(in_flight_, InFlight::kNone)) {
    case InFlight::kRefresh: {
      const int status = mg_http_status(&response);
      switch (finish_refresh(parse_token_reply(response))) {
        case Renewal::kRenewed:
          std::printf("picoloco: spotify token renewed\n");
          break;
        case Renewal::kFailed:
          if (status == kOk) {
            std::printf("picoloco: spotify token renewal failed reason=unusable_reply\n");
          } else {
            std::printf("picoloco: spotify token renewal failed reason=http_%d\n", status);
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
      break;
    }
    case InFlight::kPoll:
      finish_poll(response);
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
    case InFlight::kNone:
      break;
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
      if (!replay) {
        poller_.poll_sent(now_ms);  // A replay continues the poll already in flight.
      }
      in_flight_ = InFlight::kPoll;
      break;
    case SendResult::kNoConnection:
      scheduler_.request_sent();
      scheduler_.request_failed();
      fail_poll("connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: the poll stays due.
  }
}

core::TokenManager::Renewal UpstreamDispatcher::finish_refresh(const Reply& reply) {
  const std::uint64_t now = clock_.now_ms();
  const bool held = scheduler_.holding();
  const Renewal renewal = scheduler_.refresh_finished(reply, now, random_u32());
  if (held && renewal != Renewal::kRenewed) {
    // The scheduler dropped the held poll; the renewal's line says why.
    poller_.poll_failed(now, random_u32());
  }
  if (renewal == Renewal::kAuthExpired) {
    poller_.authorization_expired();
  }
  return renewal;
}

void UpstreamDispatcher::finish_poll(const mg_http_message& response) {
  const int status = mg_http_status(&response);
  if (scheduler_.request_answered(status) == Answer::kAwaitRefresh) {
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

void UpstreamDispatcher::fail_refresh(const char* reason) {
  static_cast<void>(finish_refresh(Reply{}));
  std::printf("picoloco: spotify token renewal failed reason=%s\n", reason);
}

void UpstreamDispatcher::fail_poll(const char* reason) {
  poller_.poll_failed(clock_.now_ms(), random_u32());
  std::printf("picoloco: spotify playback poll failed reason=%s\n", reason);
}

}  // namespace picoloco::adapters::spotify
