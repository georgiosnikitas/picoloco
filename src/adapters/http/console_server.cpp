#include "adapters/http/console_server.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "adapters/http/api_error.hpp"
#include "adapters/http/state_json.hpp"

namespace picoloco::adapters::http {
namespace {

constexpr int kOk = 200;
constexpr int kAccepted = 202;
constexpr int kForbidden = 403;
constexpr std::size_t kMaxPercentDigits = 3;
constexpr unsigned kMaxPercent = 100;
// A newly flashed console is never stale: browsers revalidate every asset,
// and its ETag changes with its content (AD-9).
constexpr const char* kAssetHeaders = "Cache-Control: no-cache\r\nConnection: close\r\n";
constexpr const char* kWebRoot = "/web";
constexpr int kServiceUnavailable = 503;
constexpr const char* kRefusalHeaders =
    "Retry-After: 1\r\nCache-Control: no-store\r\nConnection: close\r\n";

struct TransportRoute {
  const char* uri;
  core::CommandKind kind;
};

constexpr std::array<TransportRoute, 4> kTransportRoutes = {{
    {"/api/play", core::CommandKind::kPlay},
    {"/api/pause", core::CommandKind::kPause},
    {"/api/next", core::CommandKind::kNext},
    {"/api/prev", core::CommandKind::kPrev},
}};

// The transport command a path names; the query is not part of `uri`.
std::optional<core::CommandKind> transport_kind(struct mg_str uri) {
  for (const TransportRoute& route : kTransportRoutes) {
    if (mg_strcmp(uri, mg_str(route.uri)) == 0) {
      return route.kind;
    }
  }
  return std::nullopt;
}

bool mutating_route(struct mg_str uri) {
  if (transport_kind(uri) || mg_strcmp(uri, mg_str("/api/device")) == 0 ||
      mg_strcmp(uri, mg_str("/api/volume")) == 0 ||
      mg_strcmp(uri, mg_str("/api/sync")) == 0) {
    return true;
  }
#ifdef PICOLOCO_DEBUG_BUILD
  return mg_strcmp(uri, mg_str("/api/debug/hang")) == 0;
#else
  return false;
#endif
}

bool has_request_marker(mg_http_message& request) {
  const mg_str* const marker = mg_http_get_header(&request, "X-PicoLoco-Request");
  return marker != nullptr && mg_strcmp(*marker, mg_str("1")) == 0;
}

// The level a decoded `percent` value names: 1 to 3 ASCII digits, at most
// 100, so "007" is 7; anything else names none.
std::optional<std::uint8_t> volume_level(std::string_view text) {
  if (text.empty() || text.size() > kMaxPercentDigits) {
    return std::nullopt;
  }
  unsigned level = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    level = level * 10 + static_cast<unsigned>(c - '0');
  }
  if (level > kMaxPercent) {
    return std::nullopt;
  }
  return static_cast<std::uint8_t>(level);
}

// The AD-5 error reply; RATE_LIMITED also says when to retry.
void reply_error(mg_connection* c, core::ApiError error, std::uint32_t retry_after_s) {
  const ErrorJson body{error, retry_after_s};
  ErrorHeaders headers{};
  mg_http_reply(c, http_status(error), error_headers(error, retry_after_s, headers), "%M",
                print_error_json, &body);
}

}  // namespace

ConsoleServer::ConsoleServer(mg_mgr& mgr, const core::PlaybackModel& model, core::Poller& poller,
                             const core::TokenManager& tokens, core::CommandQueue& commands,
                             const ports::Clock& clock, const core::LogRing& log,
                             const core::UpstreamOutcomes& outcomes, const DiagSource& diag)
    : mgr_(mgr),
      model_(model),
      poller_(poller),
      tokens_(tokens),
      commands_(commands),
      clock_(clock),
      log_(log),
      outcomes_(outcomes),
      diag_(diag) {}

bool ConsoleServer::start(const mg_mem_file* files, const char* url) {
  mg_mem_files = files;
  listener_ = mg_http_listen(&mgr_, url, on_event, this);
  return listener_ != nullptr;
}

std::size_t ConsoleServer::open_connections() const {
  return static_cast<std::size_t>(std::count_if(
      slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.connection != nullptr; }));
}

std::uint16_t ConsoleServer::port() const {
  return listener_ == nullptr ? 0 : mg_ntohs(listener_->loc.port);
}

void ConsoleServer::on_event(mg_connection* c, int ev, void* ev_data) {
  ConsoleServer& self = *static_cast<ConsoleServer*>(c->fn_data);
  switch (ev) {
    case MG_EV_ACCEPT:
      self.accept(c);
      break;
    case MG_EV_HTTP_MSG:
      self.answer(c, *static_cast<mg_http_message*>(ev_data));
      self.close_when_sent(c);
      break;
    case MG_EV_POLL:
      self.close_when_sent(c);
      self.enforce_deadline(c);
      break;
    case MG_EV_WRITE:
      self.close_when_sent(c);
      break;
    case MG_EV_CLOSE:
      self.closed(c);
      break;
    default:
      break;
  }
}

void ConsoleServer::accept(mg_connection* c) {
  // slot_of(nullptr) finds the first free slot, a serving one before any
  // refusal slot.
  Slot* slot = slot_of(nullptr);
  if (slot == nullptr) {
    c->is_closing = 1;  // Every serving and refusal slot is taken.
    return;
  }
  *slot = Slot{};
  slot->connection = c;
  slot->refused = slot >= &slots_[kMaxConnections];
  slot->since_ms = clock_.now_ms();
}

void ConsoleServer::answer(mg_connection* c, mg_http_message& request) {
  Slot* const slot = slot_of(c);
  const bool mutating = mutating_route(request.uri);
  const bool post_without_marker =
      mutating && mg_strcmp(request.method, mg_str("POST")) == 0 &&
      !has_request_marker(request);
  const bool preflight = mutating && mg_strcmp(request.method, mg_str("OPTIONS")) == 0;
  if (post_without_marker || preflight) {
    mg_http_reply(c, kForbidden, "", "");
    if (slot != nullptr) {
      slot->answered = true;
      slot->since_ms = clock_.now_ms();
    }
    return;
  }
  if (slot != nullptr && slot->refused) {
    mg_http_reply(c, kServiceUnavailable, kRefusalHeaders, "");
    slot->answered = true;
    slot->since_ms = clock_.now_ms();
    return;
  }
  // A rate-limit wait may have ended since the last main-loop pass; every
  // answer reads the status as it stands now.
  poller_.tick(clock_.now_ms());
  const std::optional<core::CommandKind> transport = transport_kind(request.uri);
  if (mg_strcmp(request.uri, mg_str("/api/state")) == 0 &&
      mg_strcmp(request.method, mg_str("GET")) == 0) {
    const std::uint64_t now = clock_.now_ms();
    poller_.state_read(now);
    const StateJson state{model_, commands_, now};
    mg_http_reply(c, kOk, kJsonHeaders, "%M", print_state_json, &state);
  } else if (transport && mg_strcmp(request.method, mg_str("POST")) == 0) {
    queue_transport(c, *transport);
  } else if (mg_strcmp(request.uri, mg_str("/api/device")) == 0 &&
             mg_strcmp(request.method, mg_str("POST")) == 0) {
    queue_device(c, request);
  } else if (mg_strcmp(request.uri, mg_str("/api/volume")) == 0 &&
             mg_strcmp(request.method, mg_str("POST")) == 0) {
    queue_volume(c, request);
  } else if (mg_strcmp(request.uri, mg_str("/api/sync")) == 0 &&
             mg_strcmp(request.method, mg_str("POST")) == 0) {
    sync(c);
  } else if (mg_strcmp(request.uri, mg_str("/api/diag")) == 0 &&
             mg_strcmp(request.method, mg_str("GET")) == 0) {
    diagnose(c);
#ifdef PICOLOCO_DEBUG_BUILD
  } else if (mg_strcmp(request.uri, mg_str("/api/debug/hang")) == 0 &&
             mg_strcmp(request.method, mg_str("POST")) == 0) {
    // AD-11's watchdog check: closed() records the request once the answer
    // is out, and main() then hangs. A request that only arrives as its
    // connection closes can never be answered, so it asks for nothing.
    if (slot != nullptr && !c->is_closing) {
      slot->hang = true;
    }
    mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1}");
#endif
  } else {
    mg_http_serve_opts opts{};
    opts.root_dir = kWebRoot;
    opts.fs = &mg_fs_packed;
    opts.extra_headers = kAssetHeaders;
    opts.mime_types = "webmanifest=application/manifest+json";
    mg_http_serve_dir(c, &request, &opts);
  }
  if (slot != nullptr) {
    slot->answered = true;
    slot->since_ms = clock_.now_ms();
  }
}

// Validates against the cached model and queues; the body is ignored. Only
// the dispatcher ever sends the command.
void ConsoleServer::queue_transport(mg_connection* c, core::CommandKind kind) {
  const std::optional<core::ApiError> refused =
      core::check_transport(model_.status(), core::active_device(model_));
  if (refused) {
    reply_error(c, *refused, model_.retry_after_s(clock_.now_ms()));
    return;
  }
  const core::CommandQueue::Accepted accepted = commands_.enqueue(kind, clock_.now_ms());
  mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1,\"command_id\":%lu}",
                static_cast<unsigned long>(accepted.id));
}

// Reads the target from the query and validates it against the cached model,
// in AD-5's order; the body is ignored. Only the dispatcher ever sends the
// command.
void ConsoleServer::queue_device(mg_connection* c, const mg_http_message& request) {
  std::array<char, core::PlaybackModel::kDeviceIdCapacity + 1> id{};
  // At most 0 for a missing, empty, undecodable or over-long value. The
  // length counts any decoded NUL, which then matches no device.
  const int length = mg_http_get_var(&request.query, "id", id.data(), id.size());
  if (length <= 0) {
    reply_error(c, core::ApiError::kBadRequest, 0);
    return;
  }
  const std::string_view target(id.data(), static_cast<std::size_t>(length));
  const std::optional<core::ApiError> refused =
      core::check_device(model_.status(), core::find_device(model_, target));
  if (refused) {
    reply_error(c, *refused, model_.retry_after_s(clock_.now_ms()));
    return;
  }
  const core::CommandQueue::Accepted accepted = commands_.enqueue_device(target, clock_.now_ms());
  mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1,\"command_id\":%lu}",
                static_cast<unsigned long>(accepted.id));
}

// Reads the level from the query and validates it against the cached model,
// in AD-5's order; the body is ignored. Only the dispatcher ever sends the
// command, and the Pico keeps no mute state: muting is a level of 0 (AD-4).
void ConsoleServer::queue_volume(mg_connection* c, const mg_http_message& request) {
  // Three digits and the NUL. At most 0 for a missing, empty, undecodable or
  // over-long value, and the length counts any decoded NUL, which is no digit.
  std::array<char, kMaxPercentDigits + 1> text{};
  const int length = mg_http_get_var(&request.query, "percent", text.data(), text.size());
  const std::optional<std::uint8_t> level = volume_level(
      std::string_view(text.data(), length > 0 ? static_cast<std::size_t>(length) : 0));
  if (!level) {
    reply_error(c, core::ApiError::kBadRequest, 0);
    return;
  }
  const std::optional<core::ApiError> refused =
      core::check_volume(model_.status(), core::active_device(model_), model_.volume());
  if (refused) {
    reply_error(c, *refused, model_.retry_after_s(clock_.now_ms()));
    return;
  }
  const core::CommandQueue::Accepted accepted = commands_.enqueue_volume(*level, clock_.now_ms());
  mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1,\"command_id\":%lu}",
                static_cast<unsigned long>(accepted.id));
}

// A browser asked for a fresh snapshot: both polls are requested now as
// poll_now() allows, subject to the 2.5 s same-kind send gap and any
// Retry-After; one in flight absorbs it, and the reader window and blocked
// statuses still hold. AD-5 gives Sync no error, so it always answers 202;
// the query and the body are ignored. It is not a read, and only the
// dispatcher ever sends the polls (AD-3).
void ConsoleServer::sync(mg_connection* c) {
  poller_.poll_now(clock_.now_ms());
  mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1}");
}

// The diagnostics report, from what the Pico already holds; the query is
// ignored. It is not a read, so the polls neither start nor go on for it,
// and it never sends anything upstream. The connection asking is one of
// the inbound ones.
void ConsoleServer::diagnose(mg_connection* c) {
  const PlatformFacts facts = diag_.facts();
  const DiagBackoff backoff{poller_.rate_limit_retry(), facts.time_sync, tokens_.retry_state(),
                            poller_.playback_retry(), poller_.devices_retry()};
  const DiagJson report{
      clock_.now_ms(), facts, model_.status(), backoff, open_connections(), outcomes_, log_};
  mg_http_reply(c, kOk, kJsonHeaders, "%M", print_diag_json, &report);
}

// Mongoose clears pfn_data once a response is complete, including a file it
// streams out over several polls.
void ConsoleServer::close_when_sent(mg_connection* c) {
  const Slot* slot = slot_of(c);
  if (slot != nullptr && slot->answered && c->pfn_data == nullptr) {
    c->is_draining = 1;  // Sends what is queued, then closes.
  }
}

// A connection still without a whole request 3 s after its accept, or still
// sending its answer 10 s after its request, closes at once and frees its
// slot.
void ConsoleServer::enforce_deadline(mg_connection* c) {
  const Slot* slot = slot_of(c);
  if (slot == nullptr || c->is_closing) {
    return;
  }
  const std::uint64_t deadline_ms = slot->answered ? kAnswerDeadlineMs : kRequestDeadlineMs;
  const std::uint64_t now = clock_.now_ms();
  if (now >= slot->since_ms && now - slot->since_ms >= deadline_ms) {
    c->is_closing = 1;
  }
}

void ConsoleServer::closed(mg_connection* c) {
  if (c->is_listening) {
    if (c == listener_) {
      listener_ = nullptr;
    }
    return;
  }
  Slot* slot = c->is_accepted ? slot_of(c) : nullptr;
  if (slot != nullptr) {
    hang_requested_ = hang_requested_ || slot->hang;
    *slot = Slot{};
  }
}

ConsoleServer::Slot* ConsoleServer::slot_of(const mg_connection* c) {
  const auto found = std::find_if(slots_.begin(), slots_.end(),
                                  [c](const Slot& slot) { return slot.connection == c; });
  return found == slots_.end() ? nullptr : &*found;
}

}  // namespace picoloco::adapters::http
