// Live TLS exchanges with the Spotify hosts. Labelled `network` and run only
// by `ctest --preset host-network`; needs internet access and sends no
// credentials.

#include "adapters/spotify/upstream_transport.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "adapters/platform/mongoose_clock.hpp"
#include "adapters/platform/sntp_clock.hpp"
#include "adapters/platform/usb_log.hpp"
#include "core/log_ring.hpp"
#include "mongoose.h"
#include "picoloco_roots.h"

namespace picoloco::adapters::spotify {
namespace {

static_assert(MG_ENABLE_CHACHA20 == 0, "handshakes must use AES-128-GCM, as on the Pico");

using Failure = UpstreamTransport::Failure;
using Host = UpstreamTransport::Host;
using SendResult = UpstreamTransport::SendResult;

constexpr std::uint64_t kWaitLimitMs = 30000;
constexpr std::string_view kRoots(generated::kRootsPem, sizeof(generated::kRootsPem) - 1);

// A bundle without Starfield: the first block of certs/roots.pem (DigiCert
// Global Root G2, which must stay first) twice. Like the firmware's two-root
// bundle, two or more certificates take Mongoose's bundle lookup; a single
// certificate would take its single-CA path instead.
std::string_view bundle_without_starfield() {
  static const std::string kBundle = [] {
    constexpr std::string_view kEnd = "-----END CERTIFICATE-----\n";
    const std::string digicert(kRoots.substr(0, kRoots.find(kEnd) + kEnd.size()));
    return digicert + digicert;
  }();
  return kBundle;
}

class RecordingListener final : public UpstreamTransport::Listener {
 public:
  void on_response(const mg_http_message& response) override {
    ++callbacks;
    status = mg_http_status(&response);
  }
  void on_failure(Failure what) override {
    ++callbacks;
    failure = what;
  }

  int callbacks = 0;
  int status = 0;
  std::optional<Failure> failure;
};

class SpotifyTlsLiveTest : public ::testing::Test {
 protected:
  SpotifyTlsLiveTest() {
    mg_log_set(MG_LL_ERROR);
    mg_mgr_init(&mgr_);
  }

  // Closes every connection while the transport and listeners still exist.
  ~SpotifyTlsLiveTest() override { mg_mgr_free(&mgr_); }

  template <typename Done>
  bool poll_until(Done done) {
    const std::uint64_t limit_ms = clock_.now_ms() + kWaitLimitMs;
    while (!done()) {
      if (clock_.now_ms() > limit_ms) {
        return false;
      }
      mg_mgr_poll(&mgr_, 20);
    }
    return true;
  }

  void sync_time() {
    ASSERT_TRUE(poll_until([this] {
      sntp_.poll(true);
      return sntp_.time_sync().trusted();
    })) << "no SNTP reply from pool.ntp.org";
  }

  // An unauthenticated request that each host answers with an HTTP error.
  SendResult send(Host host, RecordingListener& listener) {
    if (host == Host::kApi) {
      return transport_->send(host, "GET", "/v1/me", "", "", listener);
    }
    return transport_->send(host, "POST", "/api/token",
                            "Content-Type: application/x-www-form-urlencoded\r\n", "", listener);
  }

  void exchange(Host host, RecordingListener& listener) {
    ASSERT_EQ(send(host, listener), SendResult::kAccepted);
    ASSERT_TRUE(poll_until([&listener] { return listener.callbacks > 0; }));
  }

  static void expect_response(const RecordingListener& listener) {
    EXPECT_EQ(listener.callbacks, 1);
    EXPECT_FALSE(listener.failure.has_value());
    EXPECT_GE(listener.status, 200);
    EXPECT_LT(listener.status, 600);
  }

  static void expect_connection_lost(const RecordingListener& listener) {
    EXPECT_EQ(listener.callbacks, 1);
    EXPECT_EQ(listener.failure, Failure::kConnectionLost);
    EXPECT_EQ(listener.status, 0);
  }

  mg_mgr mgr_{};
  platform::MongooseClock clock_;
  core::LogRing ring_;
  platform::UsbLog log_{ring_, clock_, true};
  platform::SntpClock sntp_{mgr_, clock_, log_};
  std::array<RecordingListener, 4> listeners_;
  std::optional<UpstreamTransport> transport_;
};

TEST_F(SpotifyTlsLiveTest, RefusesRequestsBeforeTheFirstSync) {
  transport_.emplace(mgr_, clock_, sntp_.time_sync());
  EXPECT_EQ(send(Host::kApi, listeners_[0]), SendResult::kNotTrusted);
  EXPECT_EQ(send(Host::kAccounts, listeners_[1]), SendResult::kNotTrusted);
  EXPECT_EQ(transport_->connections_opened(Host::kApi), 0u);
  EXPECT_EQ(transport_->connections_opened(Host::kAccounts), 0u);
  EXPECT_EQ(mgr_.conns, nullptr);
  EXPECT_EQ(listeners_[0].callbacks + listeners_[1].callbacks, 0);

  ASSERT_NO_FATAL_FAILURE(sync_time());
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kApi, listeners_[2]));
  expect_response(listeners_[2]);
}

TEST_F(SpotifyTlsLiveTest, EachHostAnswersTwoRequestsOnOneConnection) {
  ASSERT_NO_FATAL_FAILURE(sync_time());
  transport_.emplace(mgr_, clock_, sntp_.time_sync());
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kApi, listeners_[0]));
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kApi, listeners_[1]));
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kAccounts, listeners_[2]));
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kAccounts, listeners_[3]));
  for (const RecordingListener& listener : listeners_) {
    expect_response(listener);
  }
  EXPECT_EQ(transport_->connections_opened(Host::kApi), 1u);
  EXPECT_EQ(transport_->connections_opened(Host::kAccounts), 1u);
}

TEST_F(SpotifyTlsLiveTest, RejectsACertificateForAnotherName) {
  ASSERT_NO_FATAL_FAILURE(sync_time());
  transport_.emplace(mgr_, clock_, sntp_.time_sync(),
                     UpstreamTransport::Endpoints{{
                         {"https://api.spotify.com:443", "example.com", kRoots},
                         {"https://accounts.spotify.com:443", "accounts.spotify.com", kRoots},
                     }});
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kApi, listeners_[0]));
  expect_connection_lost(listeners_[0]);
}

TEST_F(SpotifyTlsLiveTest, RejectsAChainOutsideTheBundle) {
  ASSERT_NO_FATAL_FAILURE(sync_time());
  transport_.emplace(mgr_, clock_, sntp_.time_sync(),
                     UpstreamTransport::Endpoints{{
                         {"https://api.spotify.com:443", "api.spotify.com",
                          bundle_without_starfield()},
                         {"https://accounts.spotify.com:443", "accounts.spotify.com",
                          bundle_without_starfield()},
                     }});
  // The bundle still anchors api.spotify.com, so it is a working bundle.
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kApi, listeners_[0]));
  expect_response(listeners_[0]);
  ASSERT_NO_FATAL_FAILURE(exchange(Host::kAccounts, listeners_[1]));
  expect_connection_lost(listeners_[1]);
}

}  // namespace
}  // namespace picoloco::adapters::spotify
