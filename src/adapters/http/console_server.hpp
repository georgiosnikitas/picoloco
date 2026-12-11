#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "adapters/http/diag_json.hpp"
#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/log_ring.hpp"
#include "core/playback_model.hpp"
#include "core/poller.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_outcomes.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"

namespace picoloco::adapters::http {

// The console's HTTP server (AD-5, AD-9). GET /api/state answers from the
// cached model and the command queue, and tells the poller a browser is
// reading. POST /api/play, /api/pause, /api/next and /api/prev check a
// transport command against the cached model, POST /api/device?id=<id>
// checks a device command for the listed device with that ID, and POST
// /api/volume?percent=<n> checks a volume command for that level, 0 to 100,
// against the active device and its volume; each is queued with a 202, or
// answered with the AD-5 error, and the dispatcher alone sends it later. A
// RATE_LIMITED refusal carries the seconds left of the shared rate-limit
// wait as the snapshot counts them down. Routed API and asset requests first
// have the poller republish its status, except rejected writes and preflights,
// so a wait that ended since the last main-loop pass no longer shows.
// POST /api/sync only makes both
// polls due as the poller allows, with a 2.5 s minimum gap between forced
// sends of the same kind, and always answers 202; it is not a read (AD-3).
// Every supported mutating POST requires X-PicoLoco-Request: 1. This is a
// browser cross-origin safeguard, not authentication; OPTIONS preflights are
// denied and no CORS access is granted. GET /api/diag answers the v1
// diagnostics report (AD-12): the
// platform facts the DiagSource gathers, the model's status, the retry
// schedules of the poller, the token renewal and the time sync, the open
// connections, the upstream outcomes and the RAM log; it is not a read
// either. None ever sends anything upstream. A Debug build alone, where
// PICOLOCO_DEBUG_BUILD is defined, also answers POST /api/debug/hang with a
// 202, ignoring the query and the body, and marks its connection; once that
// connection closes, whether or not the answer reached the client,
// hang_requested() is true for good, and main() stops feeding the watchdog
// (AD-11). A request cut short, which Mongoose hands over only as its
// connection closes, marks nothing.
// Any other build has no such route. Every
// other request is served from the packed console files. Every response
// says "Connection: close" and the connection closes once it is sent, so
// idle keep-alive sockets cannot hold the at most 6 inbound connections
// (AD-10). Nor can a silent one: a connection whose request is not whole 3 s
// after it was accepted is closed, and so is one whose answer is not all
// sent 10 s after its request, which frees its slot. While all 6 are taken,
// up to 6 more connections are held in refusal slots, under the same
// deadlines; each answers its request with an empty 503, "Retry-After: 1",
// "Cache-Control: no-store" and "Connection: close", then closes, so a
// browser sees a clean refusal rather than a reset. Any connection beyond
// those 12 is closed as soon as it is accepted. Mongoose holds a pointer to
// it for every connection, so it must outlive the manager's connections.
class ConsoleServer {
 public:
  static constexpr std::size_t kMaxConnections = 6;
  static constexpr std::size_t kMaxRefusals = 6;
  // How long after its accept a connection may take to send a whole request.
  static constexpr std::uint64_t kRequestDeadlineMs = 3000;
  // How long after its request a connection may take to send all its answer.
  static constexpr std::uint64_t kAnswerDeadlineMs = 10000;

  ConsoleServer(mg_mgr& mgr, const core::PlaybackModel& model, core::Poller& poller,
                const core::TokenManager& tokens, core::CommandQueue& commands,
                const ports::Clock& clock, const core::LogRing& log,
                const core::UpstreamOutcomes& outcomes, const DiagSource& diag);
  ConsoleServer(const ConsoleServer&) = delete;
  ConsoleServer& operator=(const ConsoleServer&) = delete;

  // Serves `files`, a packed file array whose paths start with "/web/", and
  // listens on `url`, e.g. "http://0.0.0.0:80". False when it cannot listen.
  [[nodiscard]] bool start(const mg_mem_file* files, const char* url);

  // Inbound connections open now, the refused ones among them.
  std::size_t open_connections() const;

  // The port it listens on, or 0 before a successful start().
  std::uint16_t port() const;

  // True for good once a connection that a Debug build answered with the
  // hang's 202 has closed. Always false in any other build.
  bool hang_requested() const { return hang_requested_; }

 private:
  struct Slot {
    mg_connection* connection = nullptr;
    bool answered = false;
    bool hang = false;     // It asked for the Debug hang.
    bool refused = false;  // A refusal slot: its request gets the 503.
    std::uint64_t since_ms = 0;  // When it was accepted, then when it was answered.
  };

  static void on_event(mg_connection* c, int ev, void* ev_data);
  void accept(mg_connection* c);
  void answer(mg_connection* c, mg_http_message& request);
  void queue_transport(mg_connection* c, core::CommandKind kind);
  void queue_device(mg_connection* c, const mg_http_message& request);
  void queue_volume(mg_connection* c, const mg_http_message& request);
  void sync(mg_connection* c);
  void diagnose(mg_connection* c);
  void close_when_sent(mg_connection* c);
  void enforce_deadline(mg_connection* c);
  void closed(mg_connection* c);
  Slot* slot_of(const mg_connection* c);

  mg_mgr& mgr_;
  const core::PlaybackModel& model_;
  core::Poller& poller_;
  const core::TokenManager& tokens_;
  core::CommandQueue& commands_;
  const ports::Clock& clock_;
  const core::LogRing& log_;
  const core::UpstreamOutcomes& outcomes_;
  const DiagSource& diag_;
  mg_connection* listener_ = nullptr;
  // The first kMaxConnections serve; the rest refuse.
  std::array<Slot, kMaxConnections + kMaxRefusals> slots_{};
  bool hang_requested_ = false;
};

}  // namespace picoloco::adapters::http
