#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/time_sync.hpp"
#include "core/upstream_channel.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"

namespace picoloco::adapters::spotify {

// Verified, reusable, deadline-bounded HTTP/1.1 over TLS to the Spotify hosts
// (AD-7), with the core::UpstreamChannel policy for each host. Mongoose holds
// pointers into it for every connection, so it must outlive the manager's
// connections (until mg_mgr_free()).
class UpstreamTransport {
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
  // then. The response is valid only during the call, and its body must
  // never be logged.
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

  // Where a host's connection goes and what verifies its certificate. TLS
  // always uses both tls_name and ca_pem; a connection lacking either fails.
  struct Endpoint {
    const char* url;          // e.g. "https://api.spotify.com:443"
    const char* tls_name;     // SNI and certificate host-name check
    std::string_view ca_pem;  // Trust anchors in PEM
  };
  using Endpoints = std::array<Endpoint, kHostCount>;  // Indexed by Host.

  enum class SendResult : std::uint8_t {
    kAccepted,      // Exactly one listener callback follows.
    kNotTrusted,    // Refused: wall time has not been synced yet.
    kBusy,          // Refused: a request is outstanding or the connection is closing.
    kNoConnection,  // Refused: the connection could not be created.
  };

  // The Spotify hosts, trusting only the roots in certs/roots.pem.
  UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock, const core::TimeSync& time_sync);
  // For tests: other endpoints, which cannot turn verification off.
  UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock, const core::TimeSync& time_sync,
                    const Endpoints& endpoints);
  UpstreamTransport(const UpstreamTransport&) = delete;
  UpstreamTransport& operator=(const UpstreamTransport&) = delete;

  // Sends "<method> <target> HTTP/1.1" with Host and Content-Length headers.
  // `headers` holds any further header lines, each ending in "\r\n". Refusals
  // are synchronous and never call the listener.
  [[nodiscard]] SendResult send(Host host, std::string_view method, std::string_view target,
                                std::string_view headers, std::string_view body,
                                Listener& listener);

  // Connections opened to `host` so far.
  std::uint32_t connections_opened(Host host) const;

 private:
  struct Slot {
    UpstreamTransport* transport = nullptr;
    Endpoint endpoint{};
    core::UpstreamChannel channel;
    mg_connection* connection = nullptr;
    Listener* listener = nullptr;
    std::uint32_t connections_opened = 0;
  };

  static void on_event(mg_connection* c, int ev, void* ev_data);
  static void on_response(Slot& slot, mg_connection* c, mg_http_message& response);
  static void fail(Slot& slot, Failure failure);

  mg_mgr& mgr_;
  const ports::Clock& clock_;
  const core::TimeSync& time_sync_;
  std::array<Slot, kHostCount> slots_{};
};

}  // namespace picoloco::adapters::spotify
