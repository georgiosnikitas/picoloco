// The upstream transport offline: its refusals, its 10 s deadline, its TLS
// guard and its count of open connections, against a loopback listener that
// accepts and never answers.

#include "adapters/spotify/upstream_transport.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "fakes/fake_clock.hpp"
#include "mongoose.h"
#include "picoloco_roots.h"

namespace picoloco::adapters::spotify {
namespace {

using Failure = UpstreamTransport::Failure;
using Host = UpstreamTransport::Host;
using SendResult = UpstreamTransport::SendResult;

constexpr std::string_view kRoots(generated::kRootsPem, sizeof(generated::kRootsPem) - 1);

class RecordingListener final : public UpstreamTransport::Listener {
 public:
  void on_response(const mg_http_message&) override { ++callbacks; }
  void on_failure(Failure what) override {
    ++callbacks;
    failure = what;
  }

  int callbacks = 0;
  std::optional<Failure> failure;
};

// Accepts TCP connections and never answers.
class SilentServer {
 public:
  explicit SilentServer(mg_mgr& mgr) {
    listener_ = mg_listen(&mgr, "tcp://127.0.0.1:0", on_event, this);
  }

  bool listening() const { return listener_ != nullptr; }

  std::string url() const {
    if (listener_ == nullptr) {
      return {};
    }
    std::array<char, 40> text{};
    mg_snprintf(text.data(), text.size(), "https://127.0.0.1:%hu", mg_ntohs(listener_->loc.port));
    return text.data();
  }

  int accepted = 0;
  std::size_t bytes_received = 0;

 private:
  static void on_event(mg_connection* c, int ev, void*) {
    SilentServer& self = *static_cast<SilentServer*>(c->fn_data);
    if (ev == MG_EV_ACCEPT) {
      ++self.accepted;
    } else if (ev == MG_EV_READ) {
      self.bytes_received += c->recv.len;
      c->recv.len = 0;
    }
  }

  mg_connection* listener_ = nullptr;
};

class UpstreamTransportTest : public ::testing::Test {
 protected:
  UpstreamTransportTest() {
    mg_log_set(MG_LL_NONE);
    mg_mgr_init(&mgr_);
    // A synced wall clock, so TLS does not start its own SNTP.
    mg_boot_timestamp_ms = 1796000000000ULL;
    static_cast<void>(trusted_.attempt_due(0));
    trusted_.succeeded(0);
  }

  // Closes every connection while the transport and listeners still exist.
  ~UpstreamTransportTest() override { mg_mgr_free(&mgr_); }

  // Polls Mongoose until `done` holds; false after 5 s.
  template <typename Done>
  bool poll_until(Done done) {
    const std::uint64_t limit_ms = mg_millis() + 5000;
    while (!done()) {
      if (mg_millis() > limit_ms) {
        return false;
      }
      mg_mgr_poll(&mgr_, 10);
    }
    return true;
  }

  // The api slot points at the silent server; accounts is never used.
  UpstreamTransport::Endpoints silent_api(const char* tls_name, std::string_view ca_pem) {
    url_ = server_->url();
    return {{
        {url_.c_str(), tls_name, ca_pem},
        {"https://accounts.spotify.com:443", "accounts.spotify.com", kRoots},
    }};
  }

  SendResult send(Host host, RecordingListener& listener) {
    return transport_->send(host, "GET", "/", "", "", listener);
  }

  mg_mgr mgr_{};
  tests::FakeClock clock_;
  core::TimeSync untrusted_;
  core::TimeSync trusted_;
  std::optional<SilentServer> server_;
  std::string url_;
  std::array<RecordingListener, 3> listeners_;
  std::optional<UpstreamTransport> transport_;
};

TEST_F(UpstreamTransportTest, RefusesEveryHostUntilTimeIsTrusted) {
  transport_.emplace(mgr_, clock_, untrusted_);
  EXPECT_EQ(send(Host::kApi, listeners_[0]), SendResult::kNotTrusted);
  EXPECT_EQ(send(Host::kAccounts, listeners_[1]), SendResult::kNotTrusted);
  EXPECT_EQ(transport_->connections_opened(Host::kApi), 0u);
  EXPECT_EQ(transport_->connections_opened(Host::kAccounts), 0u);
  EXPECT_EQ(mgr_.conns, nullptr);
  for (int i = 0; i < 10; ++i) {
    mg_mgr_poll(&mgr_, 1);
  }
  EXPECT_EQ(listeners_[0].callbacks + listeners_[1].callbacks, 0);
}

TEST_F(UpstreamTransportTest, AConnectionThatCannotBeCreatedIsRefusedAndLeavesTheHostUsable) {
  transport_.emplace(mgr_, clock_, trusted_,
                     UpstreamTransport::Endpoints{{
                         {"", "api.spotify.com", kRoots},  // Mongoose refuses an empty URL.
                         {"https://accounts.spotify.com:443", "accounts.spotify.com", kRoots},
                     }});
  EXPECT_EQ(send(Host::kApi, listeners_[0]), SendResult::kNoConnection);
  EXPECT_EQ(send(Host::kApi, listeners_[1]), SendResult::kNoConnection);  // Not kBusy.
  EXPECT_EQ(transport_->connections_opened(Host::kApi), 0u);
  EXPECT_EQ(listeners_[0].callbacks + listeners_[1].callbacks, 0);
}

TEST_F(UpstreamTransportTest, ARequestWithoutAResponseTimesOutOnceAfterTenSeconds) {
  server_.emplace(mgr_);
  ASSERT_TRUE(server_->listening());
  transport_.emplace(mgr_, clock_, trusted_, silent_api("localhost", kRoots));
  ASSERT_EQ(send(Host::kApi, listeners_[0]), SendResult::kAccepted);
  // The TLS handshake starts and then stalls on the silent server.
  ASSERT_TRUE(poll_until([this] { return server_->bytes_received > 0; }));
  clock_.set(9999);
  for (int i = 0; i < 5; ++i) {
    mg_mgr_poll(&mgr_, 1);
  }
  EXPECT_EQ(listeners_[0].callbacks, 0);
  clock_.set(10000);
  ASSERT_TRUE(poll_until([this] { return listeners_[0].callbacks > 0; }));
  EXPECT_EQ(listeners_[0].failure, Failure::kTimeout);
  // Refused while the timed-out connection closes, then a new one opens.
  ASSERT_TRUE(poll_until([this] { return send(Host::kApi, listeners_[1]) != SendResult::kBusy; }));
  EXPECT_EQ(listeners_[0].callbacks, 1);
  EXPECT_EQ(transport_->connections_opened(Host::kApi), 2u);
}

TEST_F(UpstreamTransportTest, OpenConnectionsCountsAConnectionUntilItCloses) {
  server_.emplace(mgr_);
  ASSERT_TRUE(server_->listening());
  transport_.emplace(mgr_, clock_, trusted_, silent_api("localhost", kRoots));
  EXPECT_EQ(transport_->open_connections(), 0u);
  ASSERT_EQ(send(Host::kApi, listeners_[0]), SendResult::kAccepted);
  // The silent server holds it, stalled in the TLS handshake.
  ASSERT_TRUE(poll_until([this] { return server_->bytes_received > 0; }));
  EXPECT_EQ(transport_->open_connections(), 1u);
  // The deadline closes it.
  clock_.set(10000);
  ASSERT_TRUE(poll_until([this] { return listeners_[0].callbacks > 0; }));
  EXPECT_TRUE(poll_until([this] { return transport_->open_connections() == 0; }));
}

TEST_F(UpstreamTransportTest, TlsNeverStartsWithoutAHostNameOrTrustAnchors) {
  server_.emplace(mgr_);
  ASSERT_TRUE(server_->listening());
  struct Case {
    const char* what;
    const char* tls_name;
    std::string_view ca_pem;
  };
  const Case kCases[] = {{"no host name", "", kRoots}, {"no trust anchors", "localhost", {}}};
  for (std::size_t i = 0; i < std::size(kCases); ++i) {
    SCOPED_TRACE(kCases[i].what);
    RecordingListener& listener = listeners_[i];
    transport_.emplace(mgr_, clock_, trusted_, silent_api(kCases[i].tls_name, kCases[i].ca_pem));
    ASSERT_EQ(send(Host::kApi, listener), SendResult::kAccepted);
    // Without the guard, the handshake would stall here until the deadline.
    ASSERT_TRUE(poll_until([&listener] { return listener.callbacks > 0; }));
    EXPECT_EQ(listener.failure, Failure::kConnectionLost);
  }
  // Both requests reached the server before failing.
  EXPECT_TRUE(poll_until([this] { return server_->accepted == 2; }));
}

}  // namespace
}  // namespace picoloco::adapters::spotify
