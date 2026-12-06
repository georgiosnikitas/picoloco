// SntpClock against a loopback fake SNTP server: a reply that syncs the
// clock, and one Mongoose rejects, which ends in a close without a time. Its
// log echoes to stdout, as a Debug build's does.

#include "adapters/platform/sntp_clock.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "adapters/platform/usb_log.hpp"
#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "fakes/fake_clock.hpp"
#include "mongoose.h"

namespace picoloco::adapters::platform {
namespace {

constexpr std::uint64_t kSixHoursMs = 6ULL * 60 * 60 * 1000;

class FakeSntpServer {
 public:
  explicit FakeSntpServer(mg_mgr& mgr) {
    listener_ = mg_listen(&mgr, "udp://127.0.0.1:0", on_event, this);
  }

  std::string url() const {
    if (listener_ == nullptr) {
      return {};
    }
    std::array<char, 40> text{};
    mg_snprintf(text.data(), text.size(), "udp://127.0.0.1:%hu", mg_ntohs(listener_->loc.port));
    return text.data();
  }

  bool listening() const { return listener_ != nullptr; }

  // Stratum 0 is a kiss of death, which Mongoose rejects.
  bool kiss_of_death = false;
  // The time the server reports, in Unix seconds; late 2026 by default.
  std::uint32_t unix_seconds = 1796000000U;
  int requests = 0;

 private:
  static void on_event(mg_connection* c, int ev, void*) {
    if (ev != MG_EV_READ) {
      return;
    }
    FakeSntpServer& self = *static_cast<FakeSntpServer*>(c->fn_data);
    ++self.requests;
    std::array<std::uint8_t, 48> reply{};
    reply[0] = (4 << 3) | 4;  // Version 4, server mode.
    reply[1] = self.kiss_of_death ? 0 : 1;
    if (c->recv.len >= reply.size()) {
      std::memcpy(&reply[24], c->recv.buf + 40, 8);  // Origin: the request's transmit time.
    }
    const std::uint32_t seconds = mg_htonl(2208988800U + self.unix_seconds);  // NTP era.
    std::memcpy(&reply[32], &seconds, sizeof(seconds));                      // Receive time.
    std::memcpy(&reply[40], &seconds, sizeof(seconds));                      // Transmit time.
    mg_send(c, reply.data(), reply.size());
    c->recv.len = 0;
  }

  mg_connection* listener_ = nullptr;
};

class SntpClockTest : public ::testing::Test {
 protected:
  SntpClockTest() {
    mg_log_set(MG_LL_NONE);
    mg_mgr_init(&mgr_);
    server_.emplace(mgr_);
    url_ = server_->url();
    sntp_.emplace(mgr_, clock_, log_, url_.c_str());
  }

  // Closing an attempt that is still in flight reports it as failed.
  ~SntpClockTest() override {
    static_cast<void>(output_of([this] { mg_mgr_free(&mgr_); }));
  }

  // Polls Mongoose until the attempt ends; false after 5 s.
  bool finish_attempt() {
    const std::uint64_t limit_ms = mg_millis() + 5000;
    while (sntp_->time_sync().in_flight()) {
      if (mg_millis() > limit_ms) {
        return false;
      }
      mg_mgr_poll(&mgr_, 10);
    }
    return true;
  }

  // What `action` printed on stdout.
  template <typename Action>
  static std::string output_of(Action action) {
    testing::internal::CaptureStdout();
    action();
    std::fflush(stdout);
    return testing::internal::GetCapturedStdout();
  }

  // The RAM log's last entry as "<level> <message>".
  std::string last_logged() const {
    std::string last;
    ring_.for_each([&last](std::uint64_t, core::LogLevel level, std::string_view message) {
      last = std::string(core::to_string(level)) + " " + std::string(message);
    });
    return last;
  }

  mg_mgr mgr_{};
  tests::FakeClock clock_;
  core::LogRing ring_;
  UsbLog log_{ring_, clock_, true};
  std::optional<FakeSntpServer> server_;
  std::string url_;
  std::optional<SntpClock> sntp_;
};

TEST_F(SntpClockTest, NoAttemptWhileTheNetworkIsNotReady) {
  ASSERT_TRUE(server_->listening());
  sntp_->poll(false);
  EXPECT_FALSE(sntp_->time_sync().in_flight());
  for (int i = 0; i < 10; ++i) {
    mg_mgr_poll(&mgr_, 10);
  }
  EXPECT_EQ(server_->requests, 0);
}

TEST_F(SntpClockTest, AReplySyncsTimeAndTheNextAttemptIsSixHoursLater) {
  ASSERT_TRUE(server_->listening());
  const std::string printed = output_of([this] {
    sntp_->poll(true);
    ASSERT_TRUE(finish_attempt());
  });
  EXPECT_EQ(printed, "picoloco: time synced\n");
  EXPECT_EQ(last_logged(), "info time synced");
  EXPECT_TRUE(sntp_->time_sync().trusted());
  EXPECT_EQ(server_->requests, 1);
  clock_.set(kSixHoursMs - 1);
  sntp_->poll(true);
  EXPECT_FALSE(sntp_->time_sync().in_flight());
  clock_.set(kSixHoursMs);
  sntp_->poll(true);
  EXPECT_TRUE(sntp_->time_sync().in_flight());
}

TEST_F(SntpClockTest, ARejectedReplyIsAFailedAttemptThatBacksOff) {
  ASSERT_TRUE(server_->listening());
  server_->kiss_of_death = true;
  const std::string printed = output_of([this] {
    sntp_->poll(true);
    ASSERT_TRUE(finish_attempt());
  });
  EXPECT_EQ(printed, "picoloco: time sync failed\n");
  EXPECT_EQ(last_logged(), "warn time sync failed");
  EXPECT_FALSE(sntp_->time_sync().trusted());
  EXPECT_EQ(server_->requests, 1);
  clock_.set(999);  // The first failure waits exactly 1 s.
  sntp_->poll(true);
  EXPECT_FALSE(sntp_->time_sync().in_flight());
  clock_.set(1000);
  sntp_->poll(true);
  EXPECT_TRUE(sntp_->time_sync().in_flight());
}

TEST_F(SntpClockTest, AnImplausibleReplyIsAFailedAttemptAndKeepsTheClock) {
  ASSERT_TRUE(server_->listening());
  server_->unix_seconds = 631152000U;  // 1990-01-01, before kEarliestPlausibleMs.
  const std::uint64_t boot_timestamp_ms = mg_boot_timestamp_ms;
  const std::string printed = output_of([this] {
    sntp_->poll(true);
    ASSERT_TRUE(finish_attempt());
  });
  EXPECT_EQ(printed, "picoloco: time sync failed\n");
  EXPECT_FALSE(sntp_->time_sync().trusted());
  EXPECT_EQ(server_->requests, 1);
  EXPECT_EQ(mg_boot_timestamp_ms, boot_timestamp_ms);
}

TEST_F(SntpClockTest, AConnectionThatCannotBeCreatedIsAFailedAttempt) {
  SntpClock unreachable(mgr_, clock_, log_, "");  // Mongoose refuses an empty URL.
  EXPECT_EQ(output_of([&unreachable] { unreachable.poll(true); }),
            "picoloco: time sync failed\n");
  EXPECT_FALSE(unreachable.time_sync().in_flight());
  clock_.set(999);  // The first failure waits exactly 1 s.
  EXPECT_EQ(output_of([&unreachable] { unreachable.poll(true); }), "");
  clock_.set(1000);
  EXPECT_EQ(output_of([&unreachable] { unreachable.poll(true); }),
            "picoloco: time sync failed\n");
}

}  // namespace
}  // namespace picoloco::adapters::platform
