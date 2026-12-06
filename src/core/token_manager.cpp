#include "core/token_manager.hpp"

#include <algorithm>

namespace picoloco::core {
namespace {

constexpr std::uint64_t kMsPerS = 1000;

// Visible ASCII without '"' and '\': such a token is its own JSON string text,
// and it can never break a header line.
constexpr bool token_char(char c) { return c >= '!' && c <= '~' && c != '"' && c != '\\'; }

constexpr bool valid_token(std::string_view token, std::size_t capacity) {
  return !token.empty() && token.size() <= capacity &&
         std::all_of(token.begin(), token.end(), token_char);
}

bool usable(const TokenManager::Reply& reply) {
  return valid_token(reply.access_token, TokenManager::kAccessTokenCapacity) &&
         (reply.refresh_token.empty() ||
          valid_token(reply.refresh_token, TokenManager::kRefreshTokenCapacity)) &&
         reply.expires_in_s >= TokenManager::kMinExpiresInS &&
         reply.expires_in_s <= TokenManager::kMaxExpiresInS;
}

// Clears in place, so no copy of a token lands on the stack.
template <std::size_t N>
void wipe(Secret<N>& secret) {
  static_cast<void>(secret.assign({}));
}

}  // namespace

TokenManager::TokenManager(const ProvisionedConfig& config) {
  if (config.is_complete()) {
    refresh_token_ = config.refresh_token;
  }
}

bool TokenManager::refresh_due(std::uint64_t now_ms) const {
  return !auth_expired_ && !refresh_token_.empty() && now_ms >= retry_at_ms_ &&
         (access_token_.empty() || now_ms >= refresh_at_ms_);
}

void TokenManager::refresh_started(std::uint64_t now_ms) { started_ms_ = now_ms; }

TokenManager::Renewal TokenManager::refresh_finished(const Reply& reply, std::uint64_t now_ms,
                                                     std::uint32_t random) {
  if (auth_expired_) {
    return Renewal::kAuthExpired;  // The latch holds for the rest of the boot.
  }
  switch (reply.kind) {
    case Reply::Kind::kGranted:
      if (!usable(reply)) {
        break;
      }
      adopt(reply);
      return Renewal::kRenewed;
    case Reply::Kind::kInvalidGrant:
      latch();
      return Renewal::kAuthExpired;
    case Reply::Kind::kRateLimited: {
      const std::uint64_t wait_ms =
          reply.retry_after_s
              ? std::uint64_t{std::clamp(*reply.retry_after_s, kMinRetryAfterS, kMaxRetryAfterS)} *
                    kMsPerS
              : backoff_.next_delay_ms(random);
      retry_after_s_ = static_cast<std::uint32_t>((wait_ms + kMsPerS - 1) / kMsPerS);
      retry_at_ms_ = now_ms + wait_ms;
      return Renewal::kRateLimited;
    }
    case Reply::Kind::kFailed:
      break;
  }
  retry_at_ms_ = now_ms + backoff_.next_delay_ms(random);
  return Renewal::kFailed;
}

void TokenManager::access_token_rejected() { wipe(access_token_); }

bool TokenManager::authorized(std::uint64_t now_ms) const {
  return !auth_expired_ && !access_token_.empty() && now_ms < expires_at_ms_;
}

void TokenManager::persist_finished(bool saved) {
  persist_due_ = false;
  if (saved) {
    unsaved_ = false;
  }
}

void TokenManager::adopt(const Reply& reply) {
  static_cast<void>(access_token_.assign(reply.access_token));  // usable() checked the size.
  const std::uint64_t lifetime_ms = reply.expires_in_s * kMsPerS;
  const std::uint64_t early_ms = kRenewEarlyS * kMsPerS;
  const std::uint64_t renew_after_ms =
      std::max(lifetime_ms - std::min(lifetime_ms, early_ms), lifetime_ms / 2);
  refresh_at_ms_ = started_ms_ + renew_after_ms;
  expires_at_ms_ = started_ms_ + lifetime_ms;
  if (!reply.refresh_token.empty() && !refresh_token_.matches(reply.refresh_token)) {
    static_cast<void>(refresh_token_.assign(reply.refresh_token));
    unsaved_ = true;
  }
  persist_due_ = unsaved_;
  backoff_.reset();
  retry_at_ms_ = 0;
}

void TokenManager::latch() {
  auth_expired_ = true;
  wipe(access_token_);
  wipe(refresh_token_);
  unsaved_ = false;
  persist_due_ = false;
}

}  // namespace picoloco::core
