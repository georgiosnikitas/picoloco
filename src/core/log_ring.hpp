#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/log_level.hpp"

namespace picoloco::core {

// The RAM log (AD-12): the newest error, warn and info messages, each with
// the clock's milliseconds and its level, in exactly kCapacityBytes of
// storage, entry headers included. Entries stay whole and in order, the
// oldest first: a new one that does not fit moves the others down past as
// many of the oldest entries as it needs, so a reader never sees a wrapped
// entry. Log lines are rare, and a move is at most 4 KB.
class LogRing {
 public:
  static constexpr std::size_t kCapacityBytes = 4096;
  // An entry's header: its milliseconds, its level and its length.
  static constexpr std::size_t kEntryHeaderBytes = sizeof(std::uint64_t) + 2;

  // Keeps what log_message() keeps of `message`, recorded at `at_ms`,
  // unless `level` is kDebug.
  void append(std::uint64_t at_ms, LogLevel level, std::string_view message);

  // Calls visit(at_ms, level, message) for each entry, the oldest first.
  // Each message points into the ring, so it is valid only during the call.
  template <typename Visit>
  void for_each(Visit visit) const {
    for (std::size_t at = 0; at < used_;) {
      const Entry entry = entry_at(at);
      visit(entry.at_ms, entry.level, entry.message);
      at += kEntryHeaderBytes + entry.message.size();
    }
  }

  // Entries kept now.
  std::size_t size() const { return count_; }

 private:
  struct Entry {
    std::uint64_t at_ms = 0;
    LogLevel level = LogLevel::kInfo;
    std::string_view message;
  };

  Entry entry_at(std::size_t at) const;

  std::array<char, kCapacityBytes> bytes_{};
  std::size_t used_ = 0;
  std::size_t count_ = 0;
};

}  // namespace picoloco::core
