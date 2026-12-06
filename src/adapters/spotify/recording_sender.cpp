#include "adapters/spotify/recording_sender.hpp"

#include <cstddef>
#include <utility>

namespace picoloco::adapters::spotify {

RecordingSender::RecordingSender(UpstreamSender& inner, core::UpstreamOutcomes& outcomes,
                                 const ports::Clock& clock)
    : inner_(inner), outcomes_(outcomes), clock_(clock) {
  for (Slot& slot : slots_) {
    slot.owner = this;
  }
}

RecordingSender::SendResult RecordingSender::send(Host host, std::string_view method,
                                                  std::string_view target,
                                                  std::string_view headers,
                                                  std::string_view body, Listener& listener) {
  Slot& slot = slots_[static_cast<std::size_t>(host)];
  if (slot.listener != nullptr) {
    return SendResult::kBusy;
  }
  const std::uint64_t now = clock_.now_ms();
  const SendResult result = inner_.send(host, method, target, headers, body, slot);
  switch (result) {
    case SendResult::kAccepted:
      // No callback comes from inside send(), so the slot is filled in time.
      slot.listener = &listener;
      slot.sent_ms = now;
      slot.method.assign(method);
      slot.path.assign(core::UpstreamOutcomes::path_of(target));
      break;
    case SendResult::kNoConnection:
      outcomes_.record(now, method, target, 0, core::UpstreamFailure::kConnection, 0);
      break;
    case SendResult::kNotTrusted:
    case SendResult::kBusy:
      break;
  }
  return result;
}

void RecordingSender::Slot::on_response(const mg_http_message& response) {
  Listener* const next = finish(mg_http_status(&response), core::UpstreamFailure::kNone);
  if (next != nullptr) {
    next->on_response(response);
  }
}

void RecordingSender::Slot::on_failure(Failure failure) {
  Listener* const next =
      finish(0, failure == Failure::kTimeout ? core::UpstreamFailure::kTimeout
                                             : core::UpstreamFailure::kConnection);
  if (next != nullptr) {
    next->on_failure(failure);
  }
}

// The slot is free again before the listener runs, so the listener may send
// to the same host from its callback.
RecordingSender::Listener* RecordingSender::Slot::finish(int status,
                                                        core::UpstreamFailure failure) {
  Listener* const next = std::exchange(listener, nullptr);
  if (next == nullptr) {
    return nullptr;  // No request of ours is in flight.
  }
  const std::uint64_t now = owner->clock_.now_ms();
  owner->outcomes_.record(now, method.view(), path.view(), status, failure,
                          now > sent_ms ? now - sent_ms : 0);
  return next;
}

}  // namespace picoloco::adapters::spotify
