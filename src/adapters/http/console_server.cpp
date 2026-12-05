#include "adapters/http/console_server.hpp"

#include <algorithm>

#include "adapters/http/state_json.hpp"

namespace picoloco::adapters::http {
namespace {

constexpr int kOk = 200;
constexpr const char* kStateHeaders =
    "Content-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n";
// A newly flashed console is never stale: browsers revalidate every asset,
// and its ETag changes with its content (AD-9).
constexpr const char* kAssetHeaders = "Cache-Control: no-cache\r\nConnection: close\r\n";
constexpr const char* kWebRoot = "/web";

}  // namespace

ConsoleServer::ConsoleServer(mg_mgr& mgr, const core::PlaybackModel& model, core::Poller& poller,
                             const ports::Clock& clock)
    : mgr_(mgr), model_(model), poller_(poller), clock_(clock) {}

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
  Slot* slot = slot_of(nullptr);
  if (slot == nullptr) {
    c->is_closing = 1;  // All slots are taken.
    return;
  }
  slot->connection = c;
  slot->answered = false;
}

void ConsoleServer::answer(mg_connection* c, mg_http_message& request) {
  if (mg_strcmp(request.uri, mg_str("/api/state")) == 0 &&
      mg_strcmp(request.method, mg_str("GET")) == 0) {
    const std::uint64_t now = clock_.now_ms();
    poller_.state_read(now);
    const StateJson state{model_, now};
    mg_http_reply(c, kOk, kStateHeaders, "%M", print_state_json, &state);
  } else {
    mg_http_serve_opts opts{};
    opts.root_dir = kWebRoot;
    opts.fs = &mg_fs_packed;
    opts.extra_headers = kAssetHeaders;
    mg_http_serve_dir(c, &request, &opts);
  }
  if (Slot* slot = slot_of(c); slot != nullptr) {
    slot->answered = true;
  }
}

// Mongoose clears pfn_data once a response is complete, including a file it
// streams out over several polls.
void ConsoleServer::close_when_sent(mg_connection* c) {
  const Slot* slot = slot_of(c);
  if (slot != nullptr && slot->answered && c->pfn_data == nullptr) {
    c->is_draining = 1;  // Sends what is queued, then closes.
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
    *slot = Slot{};
  }
}

ConsoleServer::Slot* ConsoleServer::slot_of(const mg_connection* c) {
  const auto found = std::find_if(slots_.begin(), slots_.end(),
                                  [c](const Slot& slot) { return slot.connection == c; });
  return found == slots_.end() ? nullptr : &*found;
}

}  // namespace picoloco::adapters::http
