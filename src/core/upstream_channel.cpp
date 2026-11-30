#include "core/upstream_channel.hpp"

namespace picoloco::core {

UpstreamChannel::Begin UpstreamChannel::begin(bool time_trusted, std::uint64_t now_ms) {
  if (!time_trusted) {
    return Begin::kNotTrusted;
  }
  if (outstanding_ || connection_ == Connection::kClosing) {
    return Begin::kBusy;
  }
  outstanding_ = true;
  deadline_ms_ = now_ms + kDeadlineMs;
  if (connection_ == Connection::kOpen) {
    return Begin::kReuse;
  }
  connection_ = Connection::kOpen;
  return Begin::kOpen;
}

bool UpstreamChannel::complete() {
  if (!outstanding_) {
    abandon();
    return false;
  }
  outstanding_ = false;
  return true;
}

bool UpstreamChannel::expire(std::uint64_t now_ms) {
  if (!outstanding_ || now_ms < deadline_ms_) {
    return false;
  }
  outstanding_ = false;
  abandon();
  return true;
}

void UpstreamChannel::abandon() {
  if (connection_ == Connection::kOpen) {
    connection_ = Connection::kClosing;
  }
}

bool UpstreamChannel::closed() {
  const bool failed = outstanding_;
  outstanding_ = false;
  connection_ = Connection::kNone;
  return failed;
}

}  // namespace picoloco::core
