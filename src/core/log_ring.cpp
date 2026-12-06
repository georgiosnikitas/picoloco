#include "core/log_ring.hpp"

#include <cstring>

namespace picoloco::core {

static_assert(kMaxLogMessageBytes <= 0xFF, "a message's length fits its header byte");
static_assert(LogRing::kEntryHeaderBytes + kMaxLogMessageBytes <= LogRing::kCapacityBytes,
              "the longest entry fits an empty ring");

void LogRing::append(std::uint64_t at_ms, LogLevel level, std::string_view message) {
  if (level == LogLevel::kDebug) {
    return;
  }
  const std::string_view text = log_message(message);
  const std::size_t size = kEntryHeaderBytes + text.size();
  std::size_t dropped = 0;
  while (used_ - dropped + size > kCapacityBytes) {
    dropped += kEntryHeaderBytes + entry_at(dropped).message.size();
    --count_;
  }
  if (dropped > 0) {
    std::memmove(bytes_.data(), bytes_.data() + dropped, used_ - dropped);
    used_ -= dropped;
  }
  char* const out = bytes_.data() + used_;
  std::memcpy(out, &at_ms, sizeof(at_ms));
  out[sizeof(at_ms)] = static_cast<char>(level);
  out[sizeof(at_ms) + 1] = static_cast<char>(text.size());
  if (!text.empty()) {
    std::memcpy(out + kEntryHeaderBytes, text.data(), text.size());
  }
  used_ += size;
  ++count_;
}

LogRing::Entry LogRing::entry_at(std::size_t at) const {
  const char* const in = bytes_.data() + at;
  Entry entry;
  std::memcpy(&entry.at_ms, in, sizeof(entry.at_ms));
  entry.level = static_cast<LogLevel>(in[sizeof(entry.at_ms)]);
  const auto length = static_cast<unsigned char>(in[sizeof(entry.at_ms) + 1]);
  entry.message = std::string_view(in + kEntryHeaderBytes, length);
  return entry;
}

}  // namespace picoloco::core
