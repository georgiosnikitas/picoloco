#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "adapters/spotify/upstream_sender.hpp"
#include "core/fixed_string.hpp"
#include "core/upstream_outcomes.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"

namespace picoloco::adapters::spotify {

// Records how each upstream request ends in core::UpstreamOutcomes (AD-12)
// on its way through the sender it wraps, so the dispatcher's own logic is
// untouched. A request the inner sender accepts is recorded when its one
// callback comes, with its HTTP status or its failure and its time since the
// send, just before that callback goes on to the listener; one it refuses
// with kNoConnection is recorded at once as a connection failure, with a
// duration of 0. kBusy and kNotTrusted refusals are not requests, so they are
// not recorded. It keeps only the method and the path of a request in
// flight, never its query, headers or body. The inner sender keeps it as the
// listener of each accepted request, so it must outlive the manager's
// connections.
class RecordingSender final : public UpstreamSender {
 public:
  RecordingSender(UpstreamSender& inner, core::UpstreamOutcomes& outcomes,
                  const ports::Clock& clock);
  RecordingSender(const RecordingSender&) = delete;
  RecordingSender& operator=(const RecordingSender&) = delete;

  // As the inner sender's send(). With a request in flight to `host`, it is
  // refused with kBusy, as the inner sender would.
  [[nodiscard]] SendResult send(Host host, std::string_view method, std::string_view target,
                                std::string_view headers, std::string_view body,
                                Listener& listener) override;

 private:
  // The request in flight to one host and the listener it answers.
  class Slot final : public Listener {
   public:
    void on_response(const mg_http_message& response) override;
    void on_failure(Failure failure) override;

    RecordingSender* owner = nullptr;
    Listener* listener = nullptr;
    std::uint64_t sent_ms = 0;
    core::FixedString<core::UpstreamOutcome::kMethodCapacity> method;
    core::FixedString<core::UpstreamOutcome::kPathCapacity> path;

   private:
    // Records the outcome and frees the slot; returns the listener to call.
    Listener* finish(int status, core::UpstreamFailure failure);
  };

  UpstreamSender& inner_;
  core::UpstreamOutcomes& outcomes_;
  const ports::Clock& clock_;
  std::array<Slot, kHostCount> slots_{};
};

}  // namespace picoloco::adapters::spotify
