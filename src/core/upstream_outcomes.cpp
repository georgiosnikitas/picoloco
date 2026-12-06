#include "core/upstream_outcomes.hpp"

namespace picoloco::core {

void UpstreamOutcomes::record(std::uint64_t at_ms, std::string_view method,
                              std::string_view target, int status, UpstreamFailure failure,
                              std::uint64_t duration_ms) {
  std::size_t slot = first_;
  if (count_ < kCapacity) {
    slot = (first_ + count_) % kCapacity;
    ++count_;
  } else {
    first_ = (first_ + 1) % kCapacity;
  }
  UpstreamOutcome& outcome = entries_[slot];
  outcome.at_ms = at_ms;
  outcome.method.assign(method);
  outcome.path.assign(path_of(target));
  outcome.status = failure == UpstreamFailure::kNone ? status : 0;
  outcome.failure = failure;
  outcome.duration_ms = duration_ms;
}

}  // namespace picoloco::core
