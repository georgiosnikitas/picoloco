#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "mongoose.h"

namespace picoloco::adapters::spotify {

// Sends HTTP/1.1 requests to the Spotify hosts, one at a time per host. The
// TLS UpstreamTransport implements it; tests substitute a fake.
class UpstreamSender {
 public:
  enum class Host : std::uint8_t {
    kApi,       // api.spotify.com
    kAccounts,  // accounts.spotify.com
  };
  static constexpr std::size_t kHostCount = 2;

  // Why an accepted request failed.
  enum class Failure : std::uint8_t {
    kTimeout,         // No complete response within the 10 s deadline.
    kConnectionLost,  // DNS, connect, TLS verification or the connection failed.
  };

  // Gets exactly one callback per accepted request and must stay alive until
  // then. Callbacks come from mg_mgr_poll(), never from inside send(). The
  // response is valid only during the call, and its body must never be logged.
  class Listener {
   public:
    virtual void on_response(const mg_http_message& response) = 0;
    virtual void on_failure(Failure failure) = 0;

   protected:
    Listener() = default;
    Listener(const Listener&) = default;
    Listener& operator=(const Listener&) = default;
    ~Listener() = default;
  };

  enum class SendResult : std::uint8_t {
    kAccepted,      // Exactly one listener callback follows.
    kNotTrusted,    // Refused: wall time has not been synced yet.
    kBusy,          // Refused: a request is outstanding or the connection is closing.
    kNoConnection,  // Refused: the connection could not be created.
  };

  // Sends "<method> <target> HTTP/1.1" with Host and Content-Length headers.
  // `headers` holds any further header lines, each ending in "\r\n". The
  // request is copied before send() returns. Refusals are synchronous and
  // never call the listener.
  [[nodiscard]] virtual SendResult send(Host host, std::string_view method,
                                        std::string_view target, std::string_view headers,
                                        std::string_view body, Listener& listener) = 0;

 protected:
  UpstreamSender() = default;
  UpstreamSender(const UpstreamSender&) = default;
  UpstreamSender& operator=(const UpstreamSender&) = default;
  ~UpstreamSender() = default;
};

}  // namespace picoloco::adapters::spotify
