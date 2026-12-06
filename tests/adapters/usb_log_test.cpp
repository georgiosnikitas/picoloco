// The log adapter: every message but a debug one goes to the RAM log with
// the clock's time and its level, and with echo on, as in a Debug build,
// every message is also printed on stdout as "picoloco: <message>\n".

#include "adapters/platform/usb_log.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "fakes/fake_clock.hpp"

namespace picoloco::adapters::platform {
namespace {

using core::LogLevel;

struct Kept {
  std::uint64_t at_ms = 0;
  LogLevel level = LogLevel::kInfo;
  std::string message;

  bool operator==(const Kept&) const = default;
};

std::vector<Kept> kept(const core::LogRing& ring) {
  std::vector<Kept> entries;
  ring.for_each([&entries](std::uint64_t at_ms, LogLevel level, std::string_view message) {
    entries.push_back({at_ms, level, std::string(message)});
  });
  return entries;
}

class UsbLogTest : public ::testing::Test {
 protected:
  // What `action` printed on stdout.
  template <typename Action>
  static std::string output_of(Action action) {
    testing::internal::CaptureStdout();
    action();
    std::fflush(stdout);
    return testing::internal::GetCapturedStdout();
  }

  tests::FakeClock clock_;
  core::LogRing ring_;
  UsbLog echoing_{ring_, clock_, true};
  UsbLog silent_{ring_, clock_, false};
};

TEST_F(UsbLogTest, WithEchoAMessageIsPrintedAndKept) {
  clock_.set(1200);
  EXPECT_EQ(output_of([this] { echoing_.write(LogLevel::kInfo, "spotify token renewed"); }),
            "picoloco: spotify token renewed\n");
  EXPECT_EQ(kept(ring_), (std::vector<Kept>{{1200, LogLevel::kInfo, "spotify token renewed"}}));
}

TEST_F(UsbLogTest, WithoutEchoAMessageIsOnlyKept) {
  clock_.set(11300);
  EXPECT_EQ(output_of([this] { silent_.write(LogLevel::kWarn, "time sync failed"); }), "");
  clock_.set(11400);
  EXPECT_EQ(output_of([this] { silent_.write(LogLevel::kError, "console listen failed"); }), "");
  EXPECT_EQ(kept(ring_), (std::vector<Kept>{{11300, LogLevel::kWarn, "time sync failed"},
                                            {11400, LogLevel::kError, "console listen failed"}}));
}

TEST_F(UsbLogTest, ADebugMessageIsPrintedOnlyWithEchoAndNeverKept) {
  EXPECT_EQ(output_of([this] { echoing_.write(LogLevel::kDebug, "status=playing"); }),
            "picoloco: status=playing\n");
  EXPECT_EQ(output_of([this] { silent_.write(LogLevel::kDebug, "status=playing"); }), "");
  EXPECT_EQ(ring_.size(), 0U);
}

TEST_F(UsbLogTest, WritefFormatsTheMessage) {
  clock_.set(50);
  EXPECT_EQ(output_of([this] {
              echoing_.writef(LogLevel::kWarn, "wifi join failed reason=%s", "bad_auth");
              echoing_.writef(LogLevel::kWarn, "spotify token renewal failed reason=http_%d", 400);
            }),
            "picoloco: wifi join failed reason=bad_auth\n"
            "picoloco: spotify token renewal failed reason=http_400\n");
  EXPECT_EQ(kept(ring_),
            (std::vector<Kept>{
                {50, LogLevel::kWarn, "wifi join failed reason=bad_auth"},
                {50, LogLevel::kWarn, "spotify token renewal failed reason=http_400"},
            }));
}

TEST_F(UsbLogTest, AMessageIsCutTo127BytesWithoutSplittingACharacter) {
  const std::string euro = "\xE2\x82\xAC";  // 3 bytes in UTF-8.
  const std::string long_text(200, 'x');
  EXPECT_EQ(output_of([&] {
              echoing_.writef(LogLevel::kInfo, "%s", long_text.c_str());
              echoing_.write(LogLevel::kInfo, long_text);
              // Formatted into 128 bytes, the euro sign's last byte is cut off.
              echoing_.writef(LogLevel::kInfo, "%s%s", std::string(125, 'a').c_str(),
                              euro.c_str());
            }),
            "picoloco: " + std::string(127, 'x') + "\n" + "picoloco: " + std::string(127, 'x') +
                "\n" + "picoloco: " + std::string(125, 'a') + "\n");
  EXPECT_EQ(kept(ring_), (std::vector<Kept>{{0, LogLevel::kInfo, std::string(127, 'x')},
                                            {0, LogLevel::kInfo, std::string(127, 'x')},
                                            {0, LogLevel::kInfo, std::string(125, 'a')}}));
}

}  // namespace
}  // namespace picoloco::adapters::platform
