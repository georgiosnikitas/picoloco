#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/fixed_string.hpp"

namespace picoloco::core {

// Why an upstream request got no HTTP status.
enum class UpstreamFailure : std::uint8_t {
  kNone,        // It got one.
  kTimeout,     // No complete response within the deadline.
  kConnection,  // DNS, connect, TLS or the connection failed, or none could be made.
};

// "timeout" or "connection"; "" for kNone.
constexpr std::string_view to_string(UpstreamFailure failure) {
  switch (failure) {
    case UpstreamFailure::kNone:
      return "";
    case UpstreamFailure::kTimeout:
      return "timeout";
    case UpstreamFailure::kConnection:
      return "connection";
  }
  return "";
}

// How one upstream request ended: never its query, headers or body.
struct UpstreamOutcome {
  static constexpr std::size_t kMethodCapacity = 7;
  static constexpr std::size_t kPathCapacity = 32;

  std::uint64_t at_ms = 0;  // When it was recorded.
  FixedString<kMethodCapacity> method;
  FixedString<kPathCapacity> path;  // The target before its first '?'.
  int status = 0;                   // The HTTP status; 0 with a failure.
  UpstreamFailure failure = UpstreamFailure::kNone;
  std::uint64_t duration_ms = 0;  // From the accepted send.
};

// The newest kCapacity upstream outcomes (AD-12), for diagnostics.
class UpstreamOutcomes {
 public:
  static constexpr std::size_t kCapacity = 20;

  // What is kept of a request's `target`: everything before its first '?'.
  static constexpr std::string_view path_of(std::string_view target) {
    return target.substr(0, target.find('?'));
  }

  // Records an outcome at `at_ms`, dropping the oldest once kCapacity are
  // kept. The method and the path are cut to their capacities at a UTF-8
  // character boundary, and `status` counts only without a failure.
  void record(std::uint64_t at_ms, std::string_view method, std::string_view target, int status,
              UpstreamFailure failure, std::uint64_t duration_ms);

  // Calls visit(outcome) for each outcome, the oldest first.
  template <typename Visit>
  void for_each(Visit visit) const {
    for (std::size_t i = 0; i < count_; ++i) {
      visit(entries_[(first_ + i) % kCapacity]);
    }
  }

  // Outcomes kept now.
  std::size_t size() const { return count_; }

 private:
  std::array<UpstreamOutcome, kCapacity> entries_{};
  std::size_t first_ = 0;  // The oldest.
  std::size_t count_ = 0;
};

}  // namespace picoloco::core
