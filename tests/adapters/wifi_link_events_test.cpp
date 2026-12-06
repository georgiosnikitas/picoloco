// The portable half of the Wi-Fi adapter, driven with the interface events
// Mongoose's built-in TCP/IP stack and Pico W driver deliver on the Pico. Its
// log echoes to stdout, as a Debug build's does.

#include "adapters/platform/wifi_link_events.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "adapters/platform/usb_log.hpp"
#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "fakes/fake_clock.hpp"
#include "mongoose.h"

namespace picoloco::adapters::platform {
namespace {

class FakeJoin final : public WifiLinkEvents::JoinAction {
 public:
  bool join() override {
    ++joins;
    return succeeds;
  }

  int joins = 0;
  bool succeeds = true;
};

class WifiLinkEventsTest : public ::testing::Test {
 protected:
  WifiLinkEventsTest() { mg_log_set(MG_LL_NONE); }

  // Sets the state as the stack does, then reports the change.
  void change_state(std::uint8_t state) {
    interface_.state = state;
    events_.on_event(MG_TCPIP_EV_STATE_CHANGE, &interface_.state);
  }

  void go_ready(std::uint32_t ip) {
    change_state(MG_TCPIP_STATE_UP);
    interface_.ip = ip;
    change_state(MG_TCPIP_STATE_READY);
  }

  void connect_error(int status) { events_.on_event(MG_TCPIP_EV_WIFI_CONNECT_ERR, &status); }

  void tick_at(std::uint64_t now_ms) {
    clock_.set(now_ms);
    events_.on_event(MG_TCPIP_EV_TIMER_1S, nullptr);
  }

  // What `action` printed on stdout.
  template <typename Action>
  static std::string output_of(Action action) {
    testing::internal::CaptureStdout();
    action();
    std::fflush(stdout);
    return testing::internal::GetCapturedStdout();
  }

  // The RAM log's entries as "<level> <message>", oldest first.
  std::vector<std::string> logged() const {
    std::vector<std::string> entries;
    ring_.for_each([&entries](std::uint64_t, core::LogLevel level, std::string_view message) {
      entries.push_back(std::string(core::to_string(level)) + " " + std::string(message));
    });
    return entries;
  }

  mg_tcpip_if interface_{};
  tests::FakeClock clock_;
  core::LogRing ring_;
  UsbLog log_{ring_, clock_, true};
  FakeJoin join_;
  WifiLinkEvents events_{interface_, clock_, log_, join_};
};

TEST_F(WifiLinkEventsTest, IsNotReadyUnlessStartedAndReady) {
  EXPECT_FALSE(events_.ready());
  interface_.state = MG_TCPIP_STATE_READY;  // Never started: no Wi-Fi credentials.
  EXPECT_FALSE(events_.ready());
  interface_.state = MG_TCPIP_STATE_DOWN;
  events_.started();
  EXPECT_FALSE(events_.ready());
  change_state(MG_TCPIP_STATE_UP);
  EXPECT_FALSE(events_.ready());
}

TEST_F(WifiLinkEventsTest, StatusIsOffUntilStartedThenJoiningOrOnline) {
  EXPECT_EQ(events_.status(), "off");
  interface_.state = MG_TCPIP_STATE_READY;  // Never started: no Wi-Fi credentials.
  EXPECT_EQ(events_.status(), "off");
  interface_.state = MG_TCPIP_STATE_DOWN;
  events_.started();
  EXPECT_EQ(events_.status(), "joining");
  static_cast<void>(output_of([this] { go_ready(MG_IPV4(192, 168, 1, 23)); }));
  EXPECT_EQ(events_.status(), "online");
  static_cast<void>(output_of([this] { change_state(MG_TCPIP_STATE_DOWN); }));
  EXPECT_EQ(events_.status(), "joining");
  change_state(MG_TCPIP_STATE_UP);
  EXPECT_EQ(events_.status(), "joining");
}

TEST_F(WifiLinkEventsTest, EachLineIsLoggedAtItsLevel) {
  events_.started();
  static_cast<void>(output_of([this] {
    go_ready(MG_IPV4(192, 168, 1, 23));
    change_state(MG_TCPIP_STATE_DOWN);
    connect_error(WifiLinkEvents::kLinkBadAuth);
  }));
  EXPECT_EQ(logged(), (std::vector<std::string>{"info online ip=192.168.1.23 host=picoloco.local",
                                                "warn wifi link lost",
                                                "warn wifi join failed reason=bad_auth"}));
}

TEST_F(WifiLinkEventsTest, EachTransitionToReadyPrintsTheOnlineLineOnce) {
  events_.started();
  EXPECT_EQ(output_of([this] { go_ready(MG_IPV4(192, 168, 1, 23)); }),
            "picoloco: online ip=192.168.1.23 host=picoloco.local\n");
  EXPECT_TRUE(events_.ready());
  EXPECT_STREQ(events_.ip_text().data(), "192.168.1.23");
  EXPECT_EQ(output_of([this] { change_state(MG_TCPIP_STATE_READY); }), "");
}

TEST_F(WifiLinkEventsTest, LostLinkRejoinsAfterBackoffAndReportsTheNewAddress) {
  events_.started();
  static_cast<void>(output_of([this] { go_ready(MG_IPV4(192, 168, 1, 23)); }));
  clock_.set(50000);
  EXPECT_EQ(output_of([this] { change_state(MG_TCPIP_STATE_DOWN); }),
            "picoloco: wifi link lost\n");
  EXPECT_FALSE(events_.ready());
  tick_at(50999);
  EXPECT_EQ(join_.joins, 0);
  tick_at(51000);  // The first failure waits exactly 1 s.
  EXPECT_EQ(join_.joins, 1);
  tick_at(52000);  // That join is still outstanding.
  EXPECT_EQ(join_.joins, 1);
  EXPECT_EQ(output_of([this] { go_ready(MG_IPV4(192, 168, 1, 42)); }),
            "picoloco: online ip=192.168.1.42 host=picoloco.local\n");
  EXPECT_TRUE(events_.ready());
}

TEST_F(WifiLinkEventsTest, JoinErrorsPrintTheirReasonAndBackOff) {
  struct Case {
    int status;
    const char* line;
  };
  constexpr Case kCases[] = {
      {WifiLinkEvents::kLinkNoNetwork, "picoloco: wifi join failed reason=no_network\n"},
      {WifiLinkEvents::kLinkBadAuth, "picoloco: wifi join failed reason=bad_auth\n"},
      {-1, "picoloco: wifi join failed reason=failed\n"},
  };
  events_.started();
  std::uint64_t now_ms = 0;
  for (const Case& error : kCases) {
    SCOPED_TRACE(error.status);
    clock_.set(now_ms);
    EXPECT_EQ(output_of([this, &error] { connect_error(error.status); }), error.line);
    const int joins = join_.joins;
    tick_at(now_ms + 999);  // Never sooner than 1 s,
    EXPECT_EQ(join_.joins, joins);
    tick_at(now_ms + 60000);  // and never later than 60 s.
    EXPECT_EQ(join_.joins, joins + 1);
    now_ms += 60000;
  }
}

TEST_F(WifiLinkEventsTest, AJoinThatCannotStartIsAFailedJoin) {
  events_.started();
  clock_.set(1000);
  static_cast<void>(output_of([this] { connect_error(WifiLinkEvents::kLinkNoNetwork); }));
  join_.succeeds = false;
  EXPECT_EQ(output_of([this] { tick_at(2000); }), "picoloco: wifi join failed reason=failed\n");
  EXPECT_EQ(join_.joins, 1);
  join_.succeeds = true;
  tick_at(2999);
  EXPECT_EQ(join_.joins, 1);
  tick_at(62000);
  EXPECT_EQ(join_.joins, 2);
}

TEST_F(WifiLinkEventsTest, AJoinWithoutLinkForThirtySecondsRejoinsSilently) {
  events_.started();
  EXPECT_EQ(output_of([this] {
              for (std::uint64_t now_ms = 1000; now_ms <= 30000; now_ms += 1000) {
                tick_at(now_ms);
              }
            }),
            "");
  EXPECT_EQ(join_.joins, 0);
  EXPECT_EQ(output_of([this] { tick_at(31000); }), "");
  EXPECT_EQ(join_.joins, 1);
}

TEST_F(WifiLinkEventsTest, MdnsAnswersOnlyWhileReady) {
  mg_mgr mgr{};
  mgr.ifp = &interface_;
  mg_connection connection{};
  connection.mgr = &mgr;
  const std::uint8_t kNotReady[] = {MG_TCPIP_STATE_DOWN, MG_TCPIP_STATE_LINK_UP, MG_TCPIP_STATE_UP,
                                    MG_TCPIP_STATE_REQ, MG_TCPIP_STATE_IP};
  for (const std::uint8_t state : kNotReady) {
    SCOPED_TRACE(static_cast<int>(state));
    interface_.state = state;
    mg_mdns_req request{};
    request.is_resp = true;
    WifiLinkEvents::on_mdns(&connection, MG_EV_MDNS_REQ, &request);
    EXPECT_FALSE(request.is_resp);
  }
  interface_.state = MG_TCPIP_STATE_READY;
  mg_mdns_req request{};
  request.is_resp = true;
  WifiLinkEvents::on_mdns(&connection, MG_EV_MDNS_REQ, &request);
  EXPECT_TRUE(request.is_resp);
}

}  // namespace
}  // namespace picoloco::adapters::platform
