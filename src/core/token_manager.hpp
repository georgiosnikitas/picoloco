#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/backoff.hpp"
#include "core/provisioned_config.hpp"
#include "core/retry_state.hpp"
#include "core/secret.hpp"

namespace picoloco::core {

// Spotify token state and renewal decisions (AD-6). It holds the refresh token
// and the access token, which exists only in RAM. It decides when a renewal is
// due, whether a reply is usable, when a rotated refresh token must be saved,
// and latches an invalid_grant for the rest of the boot. Adapters send, parse,
// save and log.
class TokenManager {
 public:
  static constexpr std::size_t kAccessTokenCapacity = 1024;
  static constexpr std::size_t kRefreshTokenCapacity = ProvisionedConfig::kRefreshTokenCapacity;
  // The usable expires_in range, in seconds.
  static constexpr std::uint32_t kMinExpiresInS = 60;
  static constexpr std::uint32_t kMaxExpiresInS = 86400;
  // A renewal is due this long before the access token expires, or halfway
  // through its lifetime when that comes later.
  static constexpr std::uint32_t kRenewEarlyS = 300;
  // The range a Retry-After wait is clamped to, in seconds.
  static constexpr std::uint32_t kMinRetryAfterS = 1;
  static constexpr std::uint32_t kMaxRetryAfterS = 86400;

  using AccessToken = Secret<kAccessTokenCapacity>;
  using RefreshToken = Secret<kRefreshTokenCapacity>;

  // A token reply, as the adapter parsed it. The views are valid only during
  // the call that receives the reply.
  struct Reply {
    enum class Kind : std::uint8_t { kGranted, kInvalidGrant, kRateLimited, kFailed };

    Kind kind = Kind::kFailed;
    // kGranted only.
    std::string_view access_token;
    std::uint32_t expires_in_s = 0;
    // kGranted only; empty when the reply omits it.
    std::string_view refresh_token;
    // kRateLimited only: the Retry-After value, unclamped, or none when the
    // 429 gave no usable one.
    std::optional<std::uint32_t> retry_after_s;
  };

  enum class Renewal : std::uint8_t { kRenewed, kFailed, kRateLimited, kAuthExpired };

  // Holds the refresh token only when `config` is complete.
  explicit TokenManager(const ProvisionedConfig& config);
  TokenManager(const TokenManager&) = delete;
  TokenManager& operator=(const TokenManager&) = delete;

  // True when a renewal should start: the latch is not set, a refresh token is
  // held, any Backoff or Retry-After wait has passed, and there is no access
  // token or its renewal time has come.
  [[nodiscard]] bool refresh_due(std::uint64_t now_ms) const;

  // A renewal request went out at `now_ms`; a granted lifetime counts from here.
  void refresh_started(std::uint64_t now_ms);

  // Ends the renewal that refresh_started() began. A usable grant replaces the
  // access token, adopts a differing refresh token and resets the Backoff.
  // Anything else leaves both tokens as they were, except kInvalidGrant, which
  // wipes both and latches auth_expired(). A failure waits a Backoff delay
  // drawn with `random`; a rate limit waits the clamped Retry-After instead,
  // leaving the Backoff alone, or a Backoff delay when it gave none.
  Renewal refresh_finished(const Reply& reply, std::uint64_t now_ms, std::uint32_t random);

  // An API request got a 401: the access token is dropped, so a renewal is due.
  void access_token_rejected();

  // True when the access token may authorize API requests at `now_ms`.
  [[nodiscard]] bool authorized(std::uint64_t now_ms) const;

  // Spotify revoked the authorization; nothing is sent for the rest of the boot.
  bool auth_expired() const { return auth_expired_; }

  // The wait that the last kRateLimited applied, in whole seconds rounded up.
  std::uint32_t retry_after_s() const { return retry_after_s_; }

  // The renewal's retry schedule: its consecutive Backoff failures, and when
  // the next renewal may go.
  RetryState retry_state() const { return {backoff_.failures(), retry_at_ms_}; }

  const AccessToken& access_token() const { return access_token_; }
  const RefreshToken& refresh_token() const { return refresh_token_; }

  // True when the held refresh token should be saved now: the last renewal
  // left an adopted token unsaved.
  bool persist_due() const { return persist_due_; }

  // The save that persist_due() asked for ran. Only a successful one marks the
  // token saved; otherwise the next renewal asks again.
  void persist_finished(bool saved);

 private:
  void adopt(const Reply& reply);
  void latch();

  Backoff backoff_;
  AccessToken access_token_;
  RefreshToken refresh_token_;
  std::uint64_t started_ms_ = 0;
  std::uint64_t refresh_at_ms_ = 0;
  std::uint64_t expires_at_ms_ = 0;
  std::uint64_t retry_at_ms_ = 0;
  std::uint32_t retry_after_s_ = 0;
  bool unsaved_ = false;
  bool persist_due_ = false;
  bool auth_expired_ = false;
};

}  // namespace picoloco::core
