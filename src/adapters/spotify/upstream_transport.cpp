#include "adapters/spotify/upstream_transport.hpp"

#include <algorithm>
#include <utility>

// Generated into the build directory by tools/gen_roots.py. In the firmware
// this is the only file that may include it.
#include "picoloco_roots.h"

namespace picoloco::adapters::spotify {
namespace {

static_assert(MG_ENABLE_CHACHA20 == 0, "Spotify handshakes are verified with AES-128-GCM only");

using Begin = core::UpstreamChannel::Begin;
using Endpoint = UpstreamTransport::Endpoint;
using Host = UpstreamTransport::Host;

constexpr std::string_view kRoots(generated::kRootsPem, sizeof(generated::kRootsPem) - 1);

constexpr UpstreamTransport::Endpoints kSpotify = {{
    {"https://api.spotify.com:443", "api.spotify.com", kRoots},
    {"https://accounts.spotify.com:443", "accounts.spotify.com", kRoots},
}};

constexpr std::size_t index(Host host) { return static_cast<std::size_t>(host); }

// Starts TLS on any endpoint, whatever its URL scheme, and never without both
// the trust anchors and the name to verify.
void start_tls(const Endpoint& endpoint, mg_connection* c) {
  if (endpoint.tls_name == nullptr || endpoint.tls_name[0] == '\0' || endpoint.ca_pem.empty()) {
    mg_error(c, "TLS needs a CA bundle and a host name");
    return;
  }
  mg_tls_opts opts{};  // skip_verification stays false
  opts.ca = mg_str_n(endpoint.ca_pem.data(), endpoint.ca_pem.size());
  opts.name = mg_str(endpoint.tls_name);
  mg_tls_init(c, &opts);
}

void write_request(mg_connection* c, struct mg_str host, std::string_view method,
                   std::string_view target, std::string_view headers, std::string_view body) {
  // On OOM, mg_printf() closes the connection itself.
  mg_printf(c, "%.*s %.*s HTTP/1.1\r\nHost: %.*s\r\n%.*sContent-Length: %lu\r\n\r\n",
            static_cast<int>(method.size()), method.data(), static_cast<int>(target.size()),
            target.data(), static_cast<int>(host.len), host.buf, static_cast<int>(headers.size()),
            headers.data(), static_cast<unsigned long>(body.size()));
  if (!mg_send(c, body.data(), body.size()) && !c->is_closing) {
    mg_error(c, "OOM");  // Otherwise Mongoose has already reported why (e.g. "net down").
  }
}

bool header_equals(mg_http_message& message, const char* name, const char* value) {
  const struct mg_str* found = mg_http_get_header(&message, name);
  return found != nullptr && mg_strcasecmp(*found, mg_str(value)) == 0;
}

// When a connection closes mid-body, Mongoose still delivers the bytes that
// arrived; a body shorter than its Content-Length was cut off.
bool is_truncated(mg_http_message& message) {
  const struct mg_str* length = mg_http_get_header(&message, "Content-Length");
  std::size_t expected = 0;
  return length != nullptr && (!mg_str_to_num(*length, 10, &expected, sizeof(expected)) ||
                               expected != message.body.len);
}

}  // namespace

UpstreamTransport::UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock,
                                     const core::TimeSync& time_sync)
    : UpstreamTransport(mgr, clock, time_sync, kSpotify) {}

UpstreamTransport::UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock,
                                     const core::TimeSync& time_sync, const Endpoints& endpoints)
    : mgr_(mgr), clock_(clock), time_sync_(time_sync) {
  for (std::size_t i = 0; i < kHostCount; ++i) {
    slots_[i].transport = this;
    slots_[i].endpoint = endpoints[i];
  }
}

UpstreamTransport::SendResult UpstreamTransport::send(Host host, std::string_view method,
                                                     std::string_view target,
                                                     std::string_view headers,
                                                     std::string_view body, Listener& listener) {
  Slot& slot = slots_[index(host)];
  switch (slot.channel.begin(time_sync_.trusted(), clock_.now_ms())) {
    case Begin::kNotTrusted:
      return SendResult::kNotTrusted;
    case Begin::kBusy:
      return SendResult::kBusy;
    case Begin::kOpen:
      slot.connection = mg_http_connect(&mgr_, slot.endpoint.url, on_event, &slot);
      if (slot.connection == nullptr) {
        static_cast<void>(slot.channel.closed());  // Refused, so never accepted.
        return SendResult::kNoConnection;
      }
      ++slot.connections_opened;
      break;
    case Begin::kReuse:
      break;
  }
  slot.listener = &listener;
  // Mongoose holds the request until the connect and TLS handshake finish.
  write_request(slot.connection, mg_url_host(slot.endpoint.url), method, target, headers, body);
  return SendResult::kAccepted;
}

std::uint32_t UpstreamTransport::connections_opened(Host host) const {
  return slots_[index(host)].connections_opened;
}

std::size_t UpstreamTransport::open_connections() const {
  return static_cast<std::size_t>(std::count_if(
      slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.connection != nullptr; }));
}

void UpstreamTransport::on_event(mg_connection* c, int ev, void* ev_data) {
  Slot& slot = *static_cast<Slot*>(c->fn_data);
  switch (ev) {
    case MG_EV_CONNECT:
      start_tls(slot.endpoint, c);
      break;
    case MG_EV_POLL:
      if (slot.channel.expire(slot.transport->clock_.now_ms())) {
        c->is_closing = 1;
        fail(slot, Failure::kTimeout);
      }
      break;
    case MG_EV_HTTP_MSG:
      on_response(slot, c, *static_cast<mg_http_message*>(ev_data));
      break;
    case MG_EV_CLOSE:
      slot.connection = nullptr;
      if (slot.channel.closed()) {
        fail(slot, Failure::kConnectionLost);
      }
      break;
    default:
      break;
  }
}

void UpstreamTransport::on_response(Slot& slot, mg_connection* c, mg_http_message& response) {
  if (is_truncated(response)) {
    return;  // The close that follows fails the request.
  }
  if (!slot.channel.complete()) {
    c->is_closing = 1;  // Unsolicited, such as an idle 408.
    return;
  }
  if (header_equals(response, "Connection", "close")) {
    slot.channel.abandon();
    c->is_closing = 1;
  }
  std::exchange(slot.listener, nullptr)->on_response(response);
}

void UpstreamTransport::fail(Slot& slot, Failure failure) {
  std::exchange(slot.listener, nullptr)->on_failure(failure);
}

}  // namespace picoloco::adapters::spotify
