#include "adapters/spotify/upstream_dispatcher.hpp"

#include <cstdint>
#include <cstdio>
#include <string_view>

namespace picoloco::adapters::spotify {
namespace {

using Next = core::UpstreamScheduler::Next;
using Renewal = core::TokenManager::Renewal;
using Reply = core::TokenManager::Reply;
using Failure = UpstreamSender::Failure;
using Host = UpstreamSender::Host;
using SendResult = UpstreamSender::SendResult;

constexpr int kOk = 200;

std::uint32_t random_u32() {
  std::uint32_t value = 0;
  mg_random(&value, sizeof(value));
  return value;
}

}  // namespace

UpstreamDispatcher::UpstreamDispatcher(UpstreamSender& sender, core::UpstreamScheduler& scheduler,
                                       core::TokenManager& tokens,
                                       const ports::ConfigStore& store,
                                       ports::ConfigWriter& writer, const ports::Clock& clock)
    : sender_(sender),
      scheduler_(scheduler),
      tokens_(tokens),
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
  const std::uint64_t now = clock_.now_ms();
  if (!upstream_ready || scheduler_.next(now, false) != Next::kRefresh) {
    return;
  }
  const std::string_view body =
      build_refresh_body(store_.config().client_id, tokens_.refresh_token(), body_);
  const SendResult sent =
      body.empty() ? SendResult::kNoConnection
                   : sender_.send(Host::kAccounts, "POST", kTokenTarget, kFormHeader, body, *this);
  body_.fill('\0');
  switch (sent) {
    case SendResult::kAccepted:
      scheduler_.refresh_sent(now);
      break;
    case SendResult::kNoConnection:
      scheduler_.refresh_sent(now);
      fail("connection");
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;  // Not an attempt: a later poll sends it.
  }
}

void UpstreamDispatcher::on_response(const mg_http_message& response) {
  const int status = mg_http_status(&response);
  switch (scheduler_.refresh_finished(parse_token_reply(response), clock_.now_ms(), random_u32())) {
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
}

void UpstreamDispatcher::on_failure(UpstreamSender::Failure failure) {
  fail(failure == Failure::kTimeout ? "timeout" : "connection");
}

void UpstreamDispatcher::fail(const char* reason) {
  static_cast<void>(scheduler_.refresh_finished(Reply{}, clock_.now_ms(), random_u32()));
  std::printf("picoloco: spotify token renewal failed reason=%s\n", reason);
}

}  // namespace picoloco::adapters::spotify
