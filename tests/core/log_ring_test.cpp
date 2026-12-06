#include "core/log_ring.hpp"

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "core/log_level.hpp"

namespace picoloco::core {
namespace {

struct Kept {
  std::uint64_t at_ms = 0;
  LogLevel level = LogLevel::kInfo;
  std::string message;

  bool operator==(const Kept&) const = default;
};

void PrintTo(const Kept& kept, std::ostream* out) {
  *out << kept.at_ms << " " << to_string(kept.level) << " \"" << kept.message << "\"";
}

// What the ring holds, oldest first.
std::vector<Kept> kept(const LogRing& ring) {
  std::vector<Kept> entries;
  ring.for_each([&entries](std::uint64_t at_ms, LogLevel level, std::string_view message) {
    entries.push_back({at_ms, level, std::string(message)});
  });
  return entries;
}

// The bytes an entry with a message of `length` bytes takes, header included.
std::size_t entry_bytes(std::size_t length) { return LogRing::kEntryHeaderBytes + length; }

TEST(LogRingTest, KeepsErrorWarnAndInfoWithTheirTimeAndLevelButNeverDebug) {
  LogRing ring;
  EXPECT_EQ(ring.size(), 0U);
  EXPECT_TRUE(kept(ring).empty());
  ring.append(10, LogLevel::kInfo, "spotify token renewed");
  ring.append(20, LogLevel::kDebug, "status=playing ip=192.168.1.23");
  ring.append(30, LogLevel::kWarn, "time sync failed");
  ring.append(40, LogLevel::kError, "console listen failed");
  ring.append(50, LogLevel::kDebug, "status=playing");
  EXPECT_EQ(ring.size(), 3U);
  EXPECT_EQ(kept(ring), (std::vector<Kept>{{10, LogLevel::kInfo, "spotify token renewed"},
                                           {30, LogLevel::kWarn, "time sync failed"},
                                           {40, LogLevel::kError, "console listen failed"}}));
}

TEST(LogRingTest, KeepsAnEmptyMessage) {
  LogRing ring;
  ring.append(5, LogLevel::kWarn, "");
  EXPECT_EQ(kept(ring), (std::vector<Kept>{{5, LogLevel::kWarn, ""}}));
}

TEST(LogRingTest, ALongerMessageIsCutTo127Bytes) {
  LogRing ring;
  ring.append(0, LogLevel::kInfo, std::string(200, 'x'));
  ring.append(1, LogLevel::kInfo, std::string(127, 'y'));
  EXPECT_EQ(kept(ring), (std::vector<Kept>{{0, LogLevel::kInfo, std::string(127, 'x')},
                                           {1, LogLevel::kInfo, std::string(127, 'y')}}));
}

TEST(LogRingTest, TheCutNeverSplitsAUtf8Character) {
  // "€" is 3 bytes and "😀" 4 in UTF-8.
  const std::string euro = "\xE2\x82\xAC";
  const std::string grin = "\xF0\x9F\x98\x80";
  LogRing ring;
  ring.append(0, LogLevel::kInfo, std::string(126, 'a') + euro + "b");
  ring.append(1, LogLevel::kInfo, std::string(125, 'a') + grin);
  ring.append(2, LogLevel::kInfo, std::string(124, 'a') + euro + "b");
  EXPECT_EQ(kept(ring), (std::vector<Kept>{{0, LogLevel::kInfo, std::string(126, 'a')},
                                           {1, LogLevel::kInfo, std::string(125, 'a')},
                                           {2, LogLevel::kInfo, std::string(124, 'a') + euro}}));
}

// After each message, the ring holds the newest messages, whole and in order,
// that fit in 4096 bytes with their headers, and no more fit with them.
TEST(LogRingTest, KeepsTheNewestWholeEntriesThatFitIn4096Bytes) {
  LogRing ring;
  std::vector<std::string> appended;
  for (std::size_t i = 0; i < 400; ++i) {
    // From 0 to 127 bytes, so a new entry drops one old entry or several.
    const std::string message(i * 37 % 128, static_cast<char>('a' + i % 26));
    ring.append(i, LogLevel::kInfo, message);
    appended.push_back(message);
    const std::vector<Kept> entries = kept(ring);
    ASSERT_EQ(entries.size(), ring.size()) << i;
    ASSERT_FALSE(entries.empty()) << i;
    const std::size_t first = appended.size() - entries.size();
    std::size_t bytes = 0;
    for (std::size_t k = 0; k < entries.size(); ++k) {
      ASSERT_EQ(entries[k], (Kept{first + k, LogLevel::kInfo, appended[first + k]})) << i;
      bytes += entry_bytes(entries[k].message.size());
    }
    ASSERT_LE(bytes, 4096U) << i;
    if (first > 0) {
      ASSERT_GT(bytes + entry_bytes(appended[first - 1].size()), 4096U) << i;
    }
  }
}

TEST(LogRingTest, ALongEntryDropsAsManyShortOnesAsItNeeds) {
  LogRing ring;
  // Short entries until no more fit, then one of 127 bytes.
  const std::size_t shorts = 4096 / entry_bytes(1);
  for (std::size_t i = 0; i < shorts; ++i) {
    ring.append(i, LogLevel::kInfo, "s");
  }
  ASSERT_EQ(ring.size(), shorts);
  ring.append(shorts, LogLevel::kError, std::string(127, 'L'));

  const std::size_t room = 4096 - shorts * entry_bytes(1);
  const std::size_t needed = entry_bytes(127) - room;
  const std::size_t dropped = (needed + entry_bytes(1) - 1) / entry_bytes(1);
  ASSERT_GT(dropped, 1U);
  const std::vector<Kept> entries = kept(ring);
  ASSERT_EQ(entries.size(), shorts - dropped + 1);
  EXPECT_EQ(entries.front(), (Kept{dropped, LogLevel::kInfo, "s"}));
  EXPECT_EQ(entries.back(), (Kept{shorts, LogLevel::kError, std::string(127, 'L')}));
}

}  // namespace
}  // namespace picoloco::core
