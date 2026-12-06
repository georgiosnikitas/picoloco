#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "core/fixed_string.hpp"
#include "core/status.hpp"

namespace picoloco::core {

class Poller;

// The single cached snapshot of Spotify playback (AD-3). core::Poller is its
// only writer; everything else reads it as const. It lives in static storage
// and is updated in place. Its device list merges both polls: the device
// poll's list, with the device the playback poll reports, the only one that
// can be active, in place of its entry or first. It keeps when the shared
// rate-limit wait ends, so the countdown a reader sees is worked out at the
// moment it reads.
class PlaybackModel {
 public:
  static constexpr std::size_t kTitleCapacity = 256;
  static constexpr std::size_t kArtistCapacity = 256;
  static constexpr std::size_t kCoverUrlCapacity = 256;
  static constexpr std::size_t kDeviceIdCapacity = 64;
  static constexpr std::size_t kDeviceNameCapacity = 64;
  static constexpr std::size_t kDeviceTypeCapacity = 32;
  static constexpr std::size_t kMaxDevices = 16;

  struct Track {
    FixedString<kTitleCapacity> title;
    // Every artist's name, joined with ", ".
    FixedString<kArtistCapacity> artist;
    // An https:// URL, or empty when there is no usable one.
    FixedString<kCoverUrlCapacity> cover_url;
    std::uint32_t duration_ms = 0;

    bool operator==(const Track&) const = default;
  };

  struct Device {
    // Opaque; empty when Spotify gave none that fits.
    FixedString<kDeviceIdCapacity> id;
    FixedString<kDeviceNameCapacity> name;
    FixedString<kDeviceTypeCapacity> type;
    bool active = false;
    bool restricted = false;
    bool supports_volume = false;

    bool operator==(const Device&) const = default;
  };

  struct Volume {
    bool supported = false;
    // 0 to 100, or none when unknown.
    std::optional<std::uint8_t> percent;

    bool operator==(const Volume&) const = default;
  };

  Status status() const { return status_; }
  // Goes up by one with every change to a stored field below.
  std::uint32_t seq() const { return seq_; }
  // When the last successful playback poll was answered; none before one.
  std::optional<std::uint64_t> last_success_ms() const { return last_success_ms_; }
  // While the status is rate_limited, the whole seconds left at `now_ms` of
  // the shared rate-limit wait, rounded up; 0 otherwise, and once it ended.
  std::uint32_t retry_after_s(std::uint64_t now_ms) const;
  const std::optional<Track>& track() const { return track_; }
  std::uint32_t progress_ms() const { return progress_ms_; }
  // Empty when no device is active.
  const FixedString<kDeviceIdCapacity>& active_device_id() const { return active_device_id_; }
  const Volume& volume() const { return volume_; }
  std::span<const Device> devices() const;

 private:
  friend class Poller;

  Status status_ = Status::kStarting;
  std::uint32_t seq_ = 0;
  std::optional<std::uint64_t> last_success_ms_;
  // When the shared rate-limit wait ends; nothing goes to Spotify before.
  std::uint64_t retry_until_ms_ = 0;
  std::optional<Track> track_;
  std::uint32_t progress_ms_ = 0;
  FixedString<kDeviceIdCapacity> active_device_id_;
  Volume volume_;
  std::array<Device, kMaxDevices> devices_{};
  std::size_t device_count_ = 0;
};

}  // namespace picoloco::core
