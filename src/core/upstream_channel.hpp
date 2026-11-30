#pragma once

#include <cstdint>

namespace picoloco::core {

// Connection and request policy for one upstream host (AD-7). There is at most
// one connection, reused for sequential requests and reopened lazily after it
// closes, and at most one outstanding request. A request's 10 s deadline runs
// from acceptance to its complete response, covering DNS, connect and the TLS
// handshake. An accepted request ends exactly once: complete(), expire() or
// closed() reports it.
class UpstreamChannel {
 public:
  static constexpr std::uint64_t kDeadlineMs = 10000;

  enum class Begin : std::uint8_t {
    kNotTrusted,  // Refused: time is not trusted yet.
    kBusy,        // Refused: a request is outstanding or the connection is closing.
    kOpen,        // Accepted: open the connection, then send.
    kReuse,       // Accepted: send on the open connection.
  };

  [[nodiscard]] Begin begin(bool time_trusted, std::uint64_t now_ms);

  // A complete response arrived; true when it answers the outstanding request.
  // An unsolicited response (e.g. an idle 408) abandons the connection.
  [[nodiscard]] bool complete();

  // True, at most once per request, when the outstanding request's deadline
  // has passed. The request has then failed and the connection is abandoned.
  [[nodiscard]] bool expire(std::uint64_t now_ms);

  // The connection is closing: nothing is sent on it until closed().
  void abandon();

  // The connection closed. True when an outstanding request failed with it.
  [[nodiscard]] bool closed();

 private:
  enum class Connection : std::uint8_t { kNone, kOpen, kClosing };

  Connection connection_ = Connection::kNone;
  bool outstanding_ = false;
  std::uint64_t deadline_ms_ = 0;
};

}  // namespace picoloco::core
