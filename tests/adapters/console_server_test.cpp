// The console server over loopback: the packed assets generated from web/,
// the connection cap, the transport, device and volume command endpoints, the
// Sync endpoint, the diagnostics report, the Debug hang route, and end-to-end
// state reads, commands, Syncs and reports through a real Poller, model,
// command queue and dispatcher with a fake upstream sender behind the
// recording sender. The log echoes to stdout, as a Debug build's does. This
// file is also built with PICOLOCO_DEBUG_BUILD, as a Debug firmware is, and
// there only its DebugHang tests run: a Debug build answers POST
// /api/debug/hang, and any other build has no such route.

#include "adapters/http/console_server.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "adapters/http/diag_json.hpp"
#include "adapters/http/web_files.hpp"
#include "adapters/platform/usb_log.hpp"
#include "adapters/spotify/json_text.hpp"
#include "adapters/spotify/recording_sender.hpp"
#include "adapters/spotify/upstream_dispatcher.hpp"
#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/devices_reply.hpp"
#include "core/log_level.hpp"
#include "core/log_ring.hpp"
#include "core/memory_marks.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/poller.hpp"
#include "core/provisioned_config.hpp"
#include "core/retry_state.hpp"
#include "core/status.hpp"
#include "core/token_manager.hpp"
#include "core/upstream_outcomes.hpp"
#include "core/upstream_scheduler.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_config_store.hpp"
#include "fakes/fake_config_writer.hpp"
#include "fakes/fake_upstream_sender.hpp"
#include "mongoose.h"

namespace picoloco::adapters::http {
namespace {

constexpr std::string_view kGzip = "Accept-Encoding: gzip, deflate, br\r\n";

std::string fixture(std::string_view name) {
  const std::string path = std::string(PICOLOCO_FIXTURES_DIR) + "/spotify/" + std::string(name);
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

// The packed entry for `path`, e.g. "/web/index.html.gz".
std::string_view packed(std::string_view path) {
  for (const mg_mem_file* file = picoloco_web_files; file->path != nullptr; ++file) {
    if (path == file->path) {
      return std::string_view(reinterpret_cast<const char*>(file->data), file->size);
    }
  }
  ADD_FAILURE() << "no packed entry " << path;
  return {};
}

// A plain TCP client that collects everything the server sends until it
// closes the connection.
class RawClient {
 public:
  RawClient(mg_mgr& mgr, std::uint16_t port) {
    std::array<char, 40> url{};
    mg_snprintf(url.data(), url.size(), "tcp://127.0.0.1:%hu", port);
    connection_ = mg_connect(&mgr, url.data(), on_event, this);
  }

  void send(std::string_view text) {
    ASSERT_NE(connection_, nullptr);
    mg_send(connection_, text.data(), text.size());
  }

  // Closes once what was sent has gone out.
  void close() {
    ASSERT_NE(connection_, nullptr);
    connection_->is_draining = 1;
  }

  std::string received;
  bool closed = false;

 private:
  static void on_event(mg_connection* c, int ev, void*) {
    RawClient& self = *static_cast<RawClient*>(c->fn_data);
    if (ev == MG_EV_READ) {
      self.received.append(reinterpret_cast<const char*>(c->recv.buf), c->recv.len);
      c->recv.len = 0;
    } else if (ev == MG_EV_CLOSE) {
      self.closed = true;
      self.connection_ = nullptr;
    }
  }

  mg_connection* connection_ = nullptr;
};

// Known platform facts: those of the report in the Design Notes.
class FakeDiagSource final : public DiagSource {
 public:
  PlatformFacts facts() const override { return value; }

  PlatformFacts value{"power_on", "online", true, 1, core::MemoryMarks{41136, 2304, 98304, 61440}};
};

// A complete configuration whose secrets are marker values.
core::ProvisionedConfig marker_config() {
  core::ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("ssid"));
  EXPECT_TRUE(config.wifi_password.assign("password"));
  EXPECT_TRUE(config.client_id.assign("client-id-marker-0"));
  EXPECT_TRUE(config.refresh_token.assign("refresh-token-marker-0"));
  return config;
}

// A complete response, as the client received it.
class Response {
 public:
  explicit Response(std::string text) : text_(std::move(text)) {
    head_ = mg_http_parse(text_.data(), text_.size(), &message_);
  }
  Response(const Response&) = delete;
  Response& operator=(const Response&) = delete;

  bool parsed() const { return head_ > 0; }
  int status() const { return mg_http_status(&message_); }

  std::string header(const char* name) {
    const mg_str* value = mg_http_get_header(&message_, name);
    return value == nullptr ? std::string("<none>") : std::string(value->buf, value->len);
  }

  // Everything after the head, which must be exactly Content-Length bytes.
  std::string_view body() const {
    return head_ > 0 ? std::string_view(text_).substr(static_cast<std::size_t>(head_))
                     : std::string_view();
  }

  const std::string& text() const { return text_; }

 private:
  std::string text_;
  mg_http_message message_{};
  int head_ = 0;
};

class ConsoleServerTest : public ::testing::Test {
 protected:
  ConsoleServerTest() : ConsoleServerTest(core::Status::kStarting) {}

  explicit ConsoleServerTest(core::Status boot_status) : poller_(model_, boot_status) {
    mg_log_set(MG_LL_NONE);
    mg_mgr_init(&mgr_);
    started_ = server_.start(picoloco_web_files, "http://127.0.0.1:0");
  }

  // Closes every connection while the server and the clients still exist.
  ~ConsoleServerTest() override { mg_mgr_free(&mgr_); }

  // Polls Mongoose until `done` holds; false after 5 s.
  template <typename Done>
  bool poll_until(Done done) {
    const std::uint64_t limit_ms = mg_millis() + 5000;
    while (!done()) {
      if (mg_millis() > limit_ms) {
        return false;
      }
      mg_mgr_poll(&mgr_, 5);
    }
    return true;
  }

  RawClient& connect() { return clients_.emplace_back(mgr_, server_.port()); }

  // Polls Mongoose for about `ms` milliseconds of real time.
  void poll_for(std::uint64_t ms) {
    const std::uint64_t limit_ms = mg_millis() + ms;
    while (mg_millis() < limit_ms) {
      mg_mgr_poll(&mgr_, 5);
    }
  }

  // The server's end of the one inbound connection open, or null.
  mg_connection* accepted() {
    for (mg_connection* c = mgr_.conns; c != nullptr; c = c->next) {
      if (c->is_accepted) {
        return c;
      }
    }
    return nullptr;
  }

  // Sends one request on a new connection and waits for the server to answer
  // and close it.
  std::string request(std::string_view method, std::string_view target,
                      std::string_view headers = kGzip, std::string_view body = {}) {
    RawClient& client = connect();
    client.send(std::string(method) + " " + std::string(target) +
                " HTTP/1.1\r\nHost: picoloco.local\r\n" + std::string(headers) + "\r\n" +
                std::string(body));
    EXPECT_TRUE(poll_until([&] { return client.closed; })) << "the server kept the connection";
    return client.received;
  }

  std::string get(std::string_view target, std::string_view headers = kGzip) {
    return request("GET", target, headers);
  }

  std::string post(std::string_view target, std::string_view body = {}) {
    return request("POST", target,
                   "X-PicoLoco-Request: 1\r\nContent-Length: " +
                       std::to_string(body.size()) + "\r\n",
                   body);
  }

  std::string post_without_marker(std::string_view target, std::string_view body = {}) {
    return request("POST", target,
                   "Origin: http://untrusted.example\r\nContent-Length: " +
                       std::to_string(body.size()) + "\r\n",
                   body);
  }

  // Settles one poll whose reply shows a track playing on `device`, or on
  // no device at all, with the device's `volume_percent`.
  void poll_with(std::optional<core::PlaybackModel::Device> device, std::uint64_t now_ms = 0,
                 std::optional<std::uint8_t> volume_percent = std::nullopt) {
    core::PlayerReply reply;
    reply.kind = core::PlayerReply::Kind::kPlayback;
    reply.is_playing = true;
    core::PlaybackModel::Track& track = reply.track.emplace();
    EXPECT_TRUE(track.title.assign("Placeholder Track"));
    track.duration_ms = 713000;
    reply.device = device;
    reply.volume_percent = volume_percent;
    poller_.state_read(now_ms);
    poller_.poll_sent(now_ms);
    poller_.poll_finished(reply, now_ms, 0);
  }

  static core::PlaybackModel::Device speaker(bool active, bool restricted,
                                             bool supports_volume = false) {
    core::PlaybackModel::Device device;
    EXPECT_TRUE(device.id.assign("device-id-1"));
    EXPECT_TRUE(device.name.assign("Placeholder Speaker"));
    device.active = active;
    device.restricted = restricted;
    device.supports_volume = supports_volume;
    return device;
  }

  // Settles one device poll at `now_ms` that lists `ids`, in order; the IDs
  // in `restricted` are restricted.
  void list_devices(std::initializer_list<std::string_view> ids,
                    std::initializer_list<std::string_view> restricted = {},
                    std::uint64_t now_ms = 0) {
    devices_reply_.clear();
    devices_reply_.kind = core::DevicesReply::Kind::kDevices;
    for (const std::string_view id : ids) {
      core::PlaybackModel::Device& device = devices_reply_.devices[devices_reply_.count++];
      EXPECT_TRUE(device.id.assign(id));
      EXPECT_TRUE(device.name.assign("Placeholder Device"));
      device.restricted = std::find(restricted.begin(), restricted.end(), id) != restricted.end();
    }
    poller_.state_read(now_ms);
    poller_.devices_sent(now_ms);
    poller_.devices_finished(devices_reply_, now_ms, 0);
  }

  // Checks that `response` is an API reply with `status` and `body`.
  static void expect_api_reply(Response& response, int status, std::string_view body) {
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), status);
    EXPECT_EQ(response.header("Content-Type"), "application/json");
    EXPECT_EQ(response.header("Cache-Control"), "no-store");
    EXPECT_EQ(response.header("Connection"), "close");
    EXPECT_EQ(response.header("Content-Length"), std::to_string(response.body().size()));
    EXPECT_EQ(response.body(), body);
  }

  // Checks that `response` is a complete asset response for `path`.
  void expect_asset(Response& response, std::string_view path, std::string_view content_type) {
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 200);
    EXPECT_EQ(response.header("Content-Type"), content_type);
    EXPECT_EQ(response.header("Content-Encoding"), "gzip");
    EXPECT_EQ(response.header("Cache-Control"), "no-cache");
    EXPECT_EQ(response.header("Connection"), "close");
    EXPECT_EQ(response.header("Content-Length"), std::to_string(packed(path).size()));
    EXPECT_TRUE(response.body() == packed(path)) << "the body is not the packed entry for " << path;
  }

  mg_mgr mgr_{};
  tests::FakeClock clock_;
  core::PlaybackModel model_;
  core::Poller poller_;
  const core::ProvisionedConfig config_ = marker_config();
  core::TokenManager tokens_{config_};
  core::CommandQueue commands_;
  core::LogRing ring_;
  platform::UsbLog log_{ring_, clock_, true};
  core::UpstreamOutcomes outcomes_;
  FakeDiagSource diag_;
  ConsoleServer server_{mgr_,   model_, poller_,   tokens_, commands_,
                        clock_, ring_,  outcomes_, diag_};
  bool started_ = false;
  std::deque<RawClient> clients_;
  core::DevicesReply devices_reply_;
};

TEST_F(ConsoleServerTest, ListensOnTheRequestedAddress) {
  ASSERT_TRUE(started_);
  EXPECT_NE(server_.port(), 0);
  EXPECT_EQ(server_.open_connections(), 0U);
}

TEST_F(ConsoleServerTest, RootServesThePackedIndex) {
  Response response(get("/"));
  expect_asset(response, "/web/index.html.gz", "text/html; charset=utf-8");
}

TEST_F(ConsoleServerTest, ServesEveryPackedFileWithItsMimeType) {
  for (const mg_mem_file* file = picoloco_web_files; file->path != nullptr; ++file) {
    const std::string_view path = file->path;
    ASSERT_TRUE(path.starts_with("/web/") && path.ends_with(".gz")) << path;
    const std::string target(path.substr(4, path.size() - 4 - 3));  // "/<name>"
    std::string_view type = "text/plain; charset=utf-8";
    if (target.ends_with(".html")) {
      type = "text/html; charset=utf-8";
    } else if (target.ends_with(".css")) {
      type = "text/css; charset=utf-8";
    } else if (target.ends_with(".mjs") || target.ends_with(".js")) {
      type = "text/javascript; charset=utf-8";
    } else if (target.ends_with(".webmanifest")) {
      type = "application/manifest+json";
    } else if (target.ends_with(".png")) {
      type = "image/png";
    }
    SCOPED_TRACE(target);
    Response response(get(target));
    expect_asset(response, path, type);
  }
  EXPECT_FALSE(packed("/web/console.css.gz").empty());
  EXPECT_FALSE(packed("/web/app.mjs.gz").empty());
  EXPECT_FALSE(packed("/web/theme-boot.js.gz").empty());
  EXPECT_FALSE(packed("/web/manifest.webmanifest.gz").empty());
  EXPECT_FALSE(packed("/web/picoloco-icon.png.gz").empty());
}

TEST_F(ConsoleServerTest, MatchingEtagGetsANotModified) {
  Response first(get("/console.css"));
  ASSERT_EQ(first.status(), 200);
  const std::string etag = first.header("Etag");
  ASSERT_NE(etag, "<none>");
  Response revalidated(get("/console.css", std::string(kGzip) + "If-None-Match: " + etag + "\r\n"));
  ASSERT_TRUE(revalidated.parsed()) << revalidated.text();
  EXPECT_EQ(revalidated.status(), 304);
  EXPECT_EQ(revalidated.header("Cache-Control"), "no-cache");
  EXPECT_EQ(revalidated.header("Connection"), "close");
  EXPECT_TRUE(revalidated.body().empty());

  Response changed(get("/console.css", std::string(kGzip) + "If-None-Match: \"1.2\"\r\n"));
  EXPECT_EQ(changed.status(), 200);
}

TEST_F(ConsoleServerTest, UnknownPathsAndClientsWithoutGzipGetA404) {
  for (const std::string_view target : {"/missing.js", "/api/other", "/web/index.html.gz"}) {
    Response response(get(target));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << target;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache");
    EXPECT_EQ(response.header("Connection"), "close");
  }
  Response plain(get("/", ""));
  ASSERT_TRUE(plain.parsed()) << plain.text();
  EXPECT_EQ(plain.status(), 404);
  EXPECT_EQ(plain.header("Cache-Control"), "no-cache");
}

TEST_F(ConsoleServerTest, StateIsTheCachedSnapshotAndOnlyMarksARead) {
  clock_.set(5000);
  EXPECT_FALSE(poller_.poll_due(5000));
  Response response(get("/api/state?cache=bust"));
  ASSERT_TRUE(response.parsed()) << response.text();
  EXPECT_EQ(response.status(), 200);
  EXPECT_EQ(response.header("Content-Type"), "application/json");
  EXPECT_EQ(response.header("Cache-Control"), "no-store");
  EXPECT_EQ(response.header("Connection"), "close");
  EXPECT_EQ(response.header("Content-Length"), std::to_string(response.body().size()));
  EXPECT_TRUE(response.body().starts_with(R"({"v":1,"status":"starting",)")) << response.body();
  EXPECT_TRUE(poller_.poll_due(5000)) << "a read makes the next poll due";
  EXPECT_EQ(model_.seq(), 0U);
}

TEST_F(ConsoleServerTest, OnlyGetReadsTheState) {
  Response response(request("POST", "/api/state", "Content-Length: 0\r\n"));
  ASSERT_TRUE(response.parsed()) << response.text();
  EXPECT_EQ(response.status(), 404);
  EXPECT_FALSE(poller_.poll_due(0));
}

constexpr std::string_view kStateRequest = "GET /api/state HTTP/1.1\r\nHost: picoloco.local\r\n\r\n";

TEST_F(ConsoleServerTest, ConnectionsBeyondTheSixGetAnEmpty503AndTheSixCarryOn) {
  std::array<RawClient*, ConsoleServer::kMaxConnections> six{};
  for (RawClient*& client : six) {
    client = &connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  std::array<RawClient*, ConsoleServer::kMaxRefusals> refused{};
  for (RawClient*& client : refused) {
    client = &connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 12; }));
  for (RawClient* client : refused) {
    EXPECT_FALSE(client->closed) << "a refused connection waits for its request";
    client->send(kStateRequest);
  }
  for (RawClient* client : refused) {
    ASSERT_TRUE(poll_until([&] { return client->closed; }));
    Response response(client->received);
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 503);
    EXPECT_EQ(response.header("Retry-After"), "1");
    EXPECT_EQ(response.header("Cache-Control"), "no-store");
    EXPECT_EQ(response.header("Connection"), "close");
    EXPECT_EQ(response.header("Content-Length"), "0");
    EXPECT_TRUE(response.body().empty());
  }
  EXPECT_FALSE(poller_.poll_due(0)) << "a refused state request is not a read";
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  for (const RawClient* client : six) {
    EXPECT_FALSE(client->closed);
  }

  // One of the six is still served, and its slot frees once it closes.
  six[0]->send(kStateRequest);
  ASSERT_TRUE(poll_until([&] { return six[0]->closed; }));
  Response response(six[0]->received);
  EXPECT_EQ(response.status(), 200);
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 5; }));
  RawClient& replacement = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  replacement.send(kStateRequest);
  ASSERT_TRUE(poll_until([&] { return replacement.closed; }));
  EXPECT_EQ(Response(replacement.received).status(), 200) << "a freed slot serves again";
}

TEST_F(ConsoleServerTest, MarkerlessMutatingPostIsForbiddenEvenInARefusalSlot) {
  list_devices({"device-a"});
  poll_with(speaker(true, false, true));
  clock_.set(1000);
  ASSERT_EQ(poller_.next_due(1000), core::Poller::Due::kNone);

  for (std::size_t i = 0; i < ConsoleServer::kMaxConnections; ++i) {
    connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  RawClient& refused = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 7; }));
  refused.send("POST /api/sync HTTP/1.1\r\nHost: picoloco.local\r\n"
               "Content-Length: 0\r\n\r\n");

  ASSERT_TRUE(poll_until([&] { return refused.closed; }));
  Response response(refused.received);
  ASSERT_TRUE(response.parsed()) << response.text();
  EXPECT_EQ(response.status(), 403);
  EXPECT_TRUE(response.body().empty());
  EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "<none>");
  EXPECT_EQ(response.header("Access-Control-Allow-Headers"), "<none>");
  EXPECT_FALSE(poller_.poll_due(1000));
  EXPECT_FALSE(poller_.devices_due(2500));
}

TEST_F(ConsoleServerTest, AThirteenthConnectionIsClosedOnAccept) {
  for (std::size_t i = 0; i < ConsoleServer::kMaxConnections + ConsoleServer::kMaxRefusals; ++i) {
    connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 12; }));
  RawClient& thirteenth = connect();
  ASSERT_TRUE(poll_until([&] { return thirteenth.closed; }));
  EXPECT_TRUE(thirteenth.received.empty());
  EXPECT_EQ(server_.open_connections(), 12U);
}

TEST_F(ConsoleServerTest, AConnectionWithoutAWholeRequestWithin3sIsClosed) {
  clock_.set(1000);
  RawClient& silent = connect();
  RawClient& partial = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 2; }));
  partial.send("GET /api/state HTTP/1.1\r\nHost: picoloco.local\r\n");
  clock_.set(1000 + ConsoleServer::kRequestDeadlineMs - 1);
  poll_for(50);
  EXPECT_FALSE(silent.closed);
  EXPECT_FALSE(partial.closed);
  clock_.set(1000 + ConsoleServer::kRequestDeadlineMs);
  ASSERT_TRUE(poll_until([&] { return silent.closed && partial.closed; }));
  EXPECT_TRUE(silent.received.empty());
  EXPECT_TRUE(partial.received.empty());
  EXPECT_EQ(server_.open_connections(), 0U);
  EXPECT_FALSE(poller_.poll_due(0));
}

TEST_F(ConsoleServerTest, ASilentRefusedConnectionIsClosedAfter3sToo) {
  for (std::size_t i = 0; i < ConsoleServer::kMaxConnections + 1; ++i) {
    connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 7; }));
  clock_.set(ConsoleServer::kRequestDeadlineMs);
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 0; }));
  for (const RawClient& client : clients_) {
    EXPECT_TRUE(client.received.empty());
  }
}

TEST_F(ConsoleServerTest, AnAnswerNotAllSentWithin10sOfItsRequestIsClosed) {
  // The bundled app.mjs goes out MG_IO_SIZE at a time, a chunk or two per
  // poll, so one poll at a time catches it on its way whatever the sockets
  // buffer.
  RawClient& client = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 1; }));
  clock_.set(2000);
  client.send(std::string("GET /app.mjs HTTP/1.1\r\nHost: picoloco.local\r\n") + std::string(kGzip) +
              "\r\n");
  mg_connection* server_end = nullptr;
  for (int i = 0; i < 1000 && (server_end == nullptr || server_end->pfn_data == nullptr); ++i) {
    mg_mgr_poll(&mgr_, 1);
    server_end = accepted();
  }
  ASSERT_NE(server_end, nullptr);
  ASSERT_NE(server_end->pfn_data, nullptr) << "the answer must be on its way";
  clock_.set(2000 + ConsoleServer::kAnswerDeadlineMs - 1);
  mg_mgr_poll(&mgr_, 0);
  ASSERT_EQ(accepted(), server_end);
  ASSERT_NE(server_end->pfn_data, nullptr) << "the answer must still be on its way";
  EXPECT_FALSE(server_end->is_closing);
  clock_.set(2000 + ConsoleServer::kAnswerDeadlineMs);
  mg_mgr_poll(&mgr_, 0);
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 0 && client.closed; }));
  Response response(client.received);
  ASSERT_TRUE(response.parsed());
  EXPECT_LT(response.body().size(), std::stoul(response.header("Content-Length"))) << "the answer was cut off";
}

// A reload as a browser makes it while another console polls: two page
// loads and a state read at once, then both pages' render-critical files.
// Shortcut metadata requests are browser-dependent, so verify those separately.
TEST_F(ConsoleServerTest, TwoReloadsAndAStateReadAreAllServed) {
  const std::array<std::string, 3> subresources{"/theme-boot.js", "/console.css", "/app.mjs"};

  const auto send_get = [&](std::string_view target) -> RawClient& {
    RawClient& client = connect();
    client.send("GET " + std::string(target) + " HTTP/1.1\r\nHost: picoloco.local\r\n" +
                std::string(kGzip) + "\r\n");
    return client;
  };
  RawClient& first_index = send_get("/");
  RawClient& second_index = send_get("/");
  RawClient& state = send_get("/api/state");
  ASSERT_TRUE(poll_until([&] { return first_index.closed && second_index.closed && state.closed; }));
  for (RawClient* client : {&first_index, &second_index}) {
    Response response(client->received);
    expect_asset(response, "/web/index.html.gz", "text/html; charset=utf-8");
  }
  EXPECT_EQ(Response(state.received).status(), 200);

  std::vector<std::pair<RawClient*, std::string>> loads;
  for (int page = 0; page < 2; ++page) {
    for (const std::string& target : subresources) {
      loads.emplace_back(&send_get(target), target);
    }
  }
  ASSERT_TRUE(poll_until([&] {
    return std::all_of(loads.begin(), loads.end(), [](const auto& load) { return load.first->closed; });
  }));
  for (const auto& [client, target] : loads) {
    SCOPED_TRACE(target);
    Response response(client->received);
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 200);
    EXPECT_TRUE(response.body() == packed("/web" + target + ".gz"));
  }
}

// --- Transport commands ------------------------------------------------------

constexpr std::string_view kStarting =
    R"({"v":1,"error":{"code":"STARTING","message":"PicoLoco is still connecting to Spotify."}})";
constexpr std::string_view kNoActiveDevice =
    R"({"v":1,"error":{"code":"NO_ACTIVE_DEVICE","message":"Spotify has no active device."}})";

TEST_F(ConsoleServerTest, ACommandBeforeTheFirstPollIsRefusedAsStarting) {
  for (const std::string_view target : {"/api/play", "/api/pause", "/api/next", "/api/prev"}) {
    Response response(post(target));
    expect_api_reply(response, 503, kStarting);
  }
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
  EXPECT_EQ(commands_.revision(), 0U);
  EXPECT_FALSE(poller_.poll_due(0)) << "a command is not a read";
}

TEST_F(ConsoleServerTest, ACommandOnceAuthorizationExpiredIsRefused) {
  poll_with(speaker(true, false));
  poller_.authorization_expired();
  Response response(post("/api/play"));
  expect_api_reply(
      response, 503,
      R"({"v":1,"error":{"code":"AUTH_EXPIRED","message":"Spotify needs re-authorizing."}})");
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
}

TEST_F(ConsoleServerTest, ACommandWithoutAnActiveDeviceIsRefused) {
  poll_with(speaker(false, false));
  Response inactive(post("/api/pause"));
  expect_api_reply(inactive, 404, kNoActiveDevice);
  poll_with(std::nullopt, 2500);
  Response none(post("/api/prev"));
  expect_api_reply(none, 404, kNoActiveDevice);
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
}

TEST_F(ConsoleServerTest, ACommandForARestrictedDeviceIsRefused) {
  poll_with(speaker(true, true));
  Response response(post("/api/next"));
  expect_api_reply(response, 409,
                   R"({"v":1,"error":{"code":"RESTRICTED_DEVICE",)"
                   R"("message":"Spotify won't let PicoLoco control this device."}})");
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
}

TEST_F(ConsoleServerTest, AcceptedCommandsAreQueuedWithIdsCountingUp) {
  poll_with(speaker(true, false));
  clock_.set(1000);
  Response first(post("/api/next"));
  expect_api_reply(first, 202, R"({"v":1,"command_id":1})");

  // The query and the body are ignored.
  clock_.set(1100);
  Response second(post("/api/prev?device_id=elsewhere", R"({"kind":"play"})"));
  expect_api_reply(second, 202, R"({"v":1,"command_id":2})");
  const core::CommandQueue::Command* latest = commands_.latest(core::CommandClass::kTransport);
  ASSERT_NE(latest, nullptr);
  EXPECT_EQ(latest->id, 2U);
  EXPECT_EQ(latest->kind, core::CommandKind::kPrev);
  EXPECT_EQ(latest->state, core::CommandState::kQueued);
  EXPECT_EQ(latest->accepted_ms, 1100U);
  EXPECT_FALSE(commands_.in_flight()) << "the handler never sends";

  // The snapshot shows the latest one, and its seq counts the queue too.
  Response state(get("/api/state"));
  ASSERT_EQ(state.status(), 200);
  EXPECT_EQ(spotify::json_token(state.body(), "$.commands.transport"),
            R"({"id":2,"kind":"prev","state":"queued","error":null})");
  EXPECT_EQ(spotify::json_token(state.body(), "$.seq"), "3");
}

TEST_F(ConsoleServerTest, EachPathQueuesItsOwnKind) {
  struct Route {
    std::string_view target;
    core::CommandKind kind;
  };
  poll_with(speaker(true, false));
  std::uint32_t id = 0;
  for (const Route& route : {Route{"/api/play", core::CommandKind::kPlay},
                             Route{"/api/pause", core::CommandKind::kPause},
                             Route{"/api/next", core::CommandKind::kNext},
                             Route{"/api/prev", core::CommandKind::kPrev}}) {
    SCOPED_TRACE(route.target);
    ++id;
    Response response(post(route.target));
    expect_api_reply(response, 202, R"({"v":1,"command_id":)" + std::to_string(id) + "}");
    const core::CommandQueue::Command* latest = commands_.latest(core::CommandClass::kTransport);
    ASSERT_NE(latest, nullptr);
    EXPECT_EQ(latest->id, id);
    EXPECT_EQ(latest->kind, route.kind);
    EXPECT_EQ(latest->state, core::CommandState::kQueued);
  }
}

TEST_F(ConsoleServerTest, PausedAndIdleAcceptCommandsToo) {
  core::PlayerReply reply;
  reply.kind = core::PlayerReply::Kind::kPlayback;
  reply.device = speaker(true, false);
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_finished(reply, 0, 0);  // Nothing loaded: idle.
  ASSERT_EQ(model_.status(), core::Status::kIdle);
  Response idle(post("/api/next"));
  expect_api_reply(idle, 202, R"({"v":1,"command_id":1})");

  reply.track.emplace().duration_ms = 1000;
  poller_.poll_sent(2500);
  poller_.poll_finished(reply, 2500, 0);
  ASSERT_EQ(model_.status(), core::Status::kPaused);
  Response paused(post("/api/play"));
  expect_api_reply(paused, 202, R"({"v":1,"command_id":2})");
}

TEST_F(ConsoleServerTest, OnlyPostQueuesACommand) {
  poll_with(speaker(true, false));
  for (const std::string_view method : {"GET", "PUT", "DELETE"}) {
    Response response(request(method, "/api/play"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target : {"/api/play/", "/api/plays", "/api/previous"}) {
    Response response(post(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  Response markerless_unknown(post_without_marker("/api/unknown"));
  EXPECT_EQ(markerless_unknown.status(), 404);
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
}

TEST_F(ConsoleServerTest, MutatingPostsRequireMarkerAndOptionsAreNotCorsApproved) {
  list_devices({"device-a"});
  poll_with(speaker(true, false, true));
  clock_.set(1000);
  ASSERT_EQ(poller_.next_due(1000), core::Poller::Due::kNone);

  std::vector<std::string> targets = {
      "/api/play", "/api/pause", "/api/next", "/api/prev", "/api/device?id=device-a",
      "/api/volume?percent=30", "/api/sync"};
#ifdef PICOLOCO_DEBUG_BUILD
  targets.emplace_back("/api/debug/hang");
#endif
  for (const std::string& target : targets) {
    SCOPED_TRACE(target);
    Response response(post_without_marker(target));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 403);
    EXPECT_TRUE(response.body().empty());
    EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "<none>");
    EXPECT_EQ(response.header("Access-Control-Allow-Headers"), "<none>");
  }
  EXPECT_EQ(commands_.revision(), 0U);
  EXPECT_EQ(commands_.latest(core::CommandClass::kTransport), nullptr);
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice), nullptr);
  EXPECT_EQ(commands_.latest(core::CommandClass::kVolume), nullptr);
  EXPECT_FALSE(poller_.poll_due(1000));
  EXPECT_FALSE(poller_.devices_due(1000));
  EXPECT_FALSE(poller_.devices_due(2500)) << "the rejected Sync did not force a device poll";
#ifdef PICOLOCO_DEBUG_BUILD
  EXPECT_FALSE(server_.hang_requested());
#endif

  Response invalid_marker(request("POST", "/api/sync",
                                  "X-PicoLoco-Request: true\r\nContent-Length: 0\r\n"));
  ASSERT_TRUE(invalid_marker.parsed()) << invalid_marker.text();
  EXPECT_EQ(invalid_marker.status(), 403);
  EXPECT_TRUE(invalid_marker.body().empty());
  EXPECT_EQ(invalid_marker.header("Access-Control-Allow-Origin"), "<none>");
  EXPECT_FALSE(poller_.devices_due(2500));

  const std::string preflight_headers =
      "Origin: http://untrusted.example\r\n"
      "Access-Control-Request-Method: POST\r\n"
      "Access-Control-Request-Headers: x-picoloco-request\r\n";
  for (const std::string& target : targets) {
    SCOPED_TRACE(target);
    Response preflight(request("OPTIONS", target, preflight_headers));
    ASSERT_TRUE(preflight.parsed()) << preflight.text();
    EXPECT_EQ(preflight.status(), 403);
    EXPECT_TRUE(preflight.body().empty());
    EXPECT_EQ(preflight.header("Access-Control-Allow-Origin"), "<none>");
    EXPECT_EQ(preflight.header("Access-Control-Allow-Headers"), "<none>");
  }
  EXPECT_EQ(commands_.revision(), 0U);
  EXPECT_FALSE(poller_.poll_due(1000));
  EXPECT_FALSE(poller_.devices_due(1000));
  EXPECT_FALSE(poller_.devices_due(2500));
}

// --- Device commands ---------------------------------------------------------

constexpr std::string_view kBadRequest =
    R"({"v":1,"error":{"code":"BAD_REQUEST","message":"PicoLoco didn't understand the request."}})";
constexpr std::string_view kRestrictedDevice =
    R"({"v":1,"error":{"code":"RESTRICTED_DEVICE",)"
    R"("message":"Spotify won't let PicoLoco control this device."}})";

TEST_F(ConsoleServerTest, AcceptedDeviceCommandIsQueuedWithItsTarget) {
  list_devices({"device-a", "device-b"});
  poll_with(speaker(true, false));
  ASSERT_EQ(model_.status(), core::Status::kPlaying);
  ASSERT_EQ(model_.devices().size(), 3U);
  clock_.set(1000);
  // The body is ignored.
  Response response(post("/api/device?id=device-b", R"({"id":"device-a"})"));
  expect_api_reply(response, 202, R"({"v":1,"command_id":1})");
  const core::CommandQueue::Command* latest = commands_.latest(core::CommandClass::kDevice);
  ASSERT_NE(latest, nullptr);
  EXPECT_EQ(latest->kind, core::CommandKind::kDevice);
  EXPECT_EQ(latest->state, core::CommandState::kQueued);
  EXPECT_EQ(latest->device_id, std::string_view("device-b"));
  EXPECT_EQ(latest->accepted_ms, 1000U);
  EXPECT_FALSE(commands_.in_flight()) << "the handler never sends";

  // The snapshot shows it without its target, and its seq counts it.
  const std::uint32_t seq = model_.seq();
  Response state(get("/api/state"));
  ASSERT_EQ(state.status(), 200);
  EXPECT_EQ(spotify::json_token(state.body(), "$.commands.device"),
            R"({"id":1,"kind":"device","state":"queued","error":null})");
  EXPECT_EQ(spotify::json_token(state.body(), "$.seq"), std::to_string(seq + 1));
  EXPECT_EQ(spotify::json_token(state.body(), "$.commands.transport"), "null");

  // The target that is already active is accepted too.
  Response active(post("/api/device?id=device-id-1"));
  expect_api_reply(active, 202, R"({"v":1,"command_id":2})");
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice)->device_id,
            std::string_view("device-id-1"));
}

TEST_F(ConsoleServerTest, DeviceIdIsUrlDecodedAndMatchedExactly) {
  const std::string longest(core::PlaybackModel::kDeviceIdCapacity, 'x');
  list_devices({"dev\"ice\\1 +", longest, "device-a"});
  poll_with(speaker(true, false));
  Response escaped(post("/api/device?id=dev%22ice%5C1%20%2B"));
  expect_api_reply(escaped, 202, R"({"v":1,"command_id":1})");
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice)->device_id,
            std::string_view("dev\"ice\\1 +"));
  Response full(post("/api/device?id=" + longest));
  expect_api_reply(full, 202, R"({"v":1,"command_id":2})");
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice)->device_id, std::string_view(longest));

  // A decoded NUL is part of the ID, so it matches nothing.
  for (const std::string_view target :
       {"/api/device?id=device-a%00", "/api/device?id=DEV%22ICE%5C1%20%2B", "/api/device?id=dev",
        "/api/device?id=device-id"}) {
    Response response(post(target));
    expect_api_reply(response, 404, kNoActiveDevice);
  }
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice)->id, 2U);
}

TEST_F(ConsoleServerTest, MalformedDeviceIdIsABadRequestBeforeAnythingElse) {
  // Even while starting, with nothing listed.
  const std::string too_long = "/api/device?id=" + std::string(65, 'x');
  for (const std::string_view target :
       {std::string_view("/api/device"), std::string_view("/api/device?id="),
        std::string_view("/api/device?id=%zz"), std::string_view("/api/device?id=%4"),
        std::string_view("/api/device?ids=device-a"), std::string_view(too_long)}) {
    Response response(post(target));
    expect_api_reply(response, 400, kBadRequest);
  }
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice), nullptr);
  EXPECT_EQ(commands_.revision(), 0U);
}

TEST_F(ConsoleServerTest, UnlistedOrRestrictedTargetIsRefused) {
  list_devices({"device-a", "device-b"}, {"device-b"});
  poll_with(speaker(true, false));
  Response unknown(post("/api/device?id=device-c"));
  expect_api_reply(unknown, 404, kNoActiveDevice);
  Response restricted(post("/api/device?id=device-b"));
  expect_api_reply(restricted, 409, kRestrictedDevice);
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice), nullptr);
}

TEST_F(ConsoleServerTest, OnlyPostQueuesADeviceCommand) {
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  for (const std::string_view method : {"GET", "PUT", "DELETE"}) {
    Response response(request(method, "/api/device?id=device-a"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target : {"/api/device/?id=device-a", "/api/devices?id=device-a"}) {
    Response response(post(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice), nullptr);
}

// The AD-5 status rules for a device command against a listed device that is
// not restricted, from each boot status that the device poll leaves alone.
struct DeviceStatusCase {
  core::Status status;
  int http_status;
  std::string_view body;
  std::string_view retry_after;  // The Retry-After header, or "<none>".
};

void PrintTo(const DeviceStatusCase& c, std::ostream* out) { *out << core::to_string(c.status); }

std::string status_case_name(const ::testing::TestParamInfo<DeviceStatusCase>& info) {
  return std::string(core::to_string(info.param.status));
}

constexpr std::string_view kUnprovisioned =
    R"({"v":1,"error":{"code":"UNPROVISIONED","message":"PicoLoco isn't set up for Spotify yet."}})";
constexpr std::string_view kAuthExpired =
    R"({"v":1,"error":{"code":"AUTH_EXPIRED","message":"Spotify needs re-authorizing."}})";
constexpr std::string_view kOffline =
    R"({"v":1,"error":{"code":"OFFLINE","message":"PicoLoco can't reach the internet."}})";
constexpr std::string_view kRateLimited =
    R"({"v":1,"error":{"code":"RATE_LIMITED",)"
    R"("message":"Spotify asked PicoLoco to slow down.","retry_after_s":0}})";

class ConsoleDeviceStatusTest : public ConsoleServerTest,
                                public ::testing::WithParamInterface<DeviceStatusCase> {
 protected:
  ConsoleDeviceStatusTest() : ConsoleServerTest(GetParam().status) {}
};

TEST_P(ConsoleDeviceStatusTest, AnswersAsAd5Says) {
  const DeviceStatusCase& c = GetParam();
  list_devices({"device-a"});
  ASSERT_EQ(model_.status(), c.status) << "a device poll never changes the status";
  Response response(post("/api/device?id=device-a"));
  expect_api_reply(response, c.http_status, c.body);
  EXPECT_EQ(response.header("Retry-After"), c.retry_after);
  EXPECT_EQ(commands_.latest(core::CommandClass::kDevice) != nullptr, c.http_status == 202);
}

INSTANTIATE_TEST_SUITE_P(
    Statuses, ConsoleDeviceStatusTest,
    ::testing::Values(
        DeviceStatusCase{core::Status::kStarting, 503, kStarting, "<none>"},
        DeviceStatusCase{core::Status::kUnprovisioned, 503, kUnprovisioned, "<none>"},
        DeviceStatusCase{core::Status::kAuthExpired, 503, kAuthExpired, "<none>"},
        DeviceStatusCase{core::Status::kOffline, 503, kOffline, "<none>"},
        DeviceStatusCase{core::Status::kRateLimited, 429, kRateLimited, "0"},
        DeviceStatusCase{core::Status::kNoActiveDevice, 202, R"({"v":1,"command_id":1})",
                         "<none>"},
        DeviceStatusCase{core::Status::kSpotifyUnavailable, 202, R"({"v":1,"command_id":1})",
                         "<none>"}),
    status_case_name);

TEST_F(ConsoleServerTest, IdlePausedAndPlayingAcceptDeviceCommands) {
  list_devices({"device-a"});
  core::PlayerReply reply;
  reply.kind = core::PlayerReply::Kind::kNoPlayback;
  poller_.poll_sent(0);
  poller_.poll_finished(reply, 0, 0);
  ASSERT_EQ(model_.status(), core::Status::kIdle);
  ASSERT_EQ(core::active_device(model_), nullptr);
  Response idle(post("/api/device?id=device-a"));
  expect_api_reply(idle, 202, R"({"v":1,"command_id":1})");

  reply.kind = core::PlayerReply::Kind::kPlayback;
  reply.track.emplace().duration_ms = 1000;
  reply.device = speaker(true, false);
  poller_.poll_sent(2500);
  poller_.poll_finished(reply, 2500, 0);
  ASSERT_EQ(model_.status(), core::Status::kPaused);
  Response paused(post("/api/device?id=device-a"));
  expect_api_reply(paused, 202, R"({"v":1,"command_id":2})");

  poll_with(speaker(true, false), 5000);
  ASSERT_EQ(model_.status(), core::Status::kPlaying);
  Response playing(post("/api/device?id=device-a"));
  expect_api_reply(playing, 202, R"({"v":1,"command_id":3})");
}

// --- Volume commands ---------------------------------------------------------

constexpr std::string_view kVolumeUnsupported =
    R"({"v":1,"error":{"code":"VOLUME_UNSUPPORTED",)"
    R"("message":"Spotify can't set this device's volume."}})";

const core::CommandQueue::Command* latest_volume(const core::CommandQueue& commands) {
  return commands.latest(core::CommandClass::kVolume);
}

TEST_F(ConsoleServerTest, AcceptedVolumeCommandIsQueuedWithItsLevel) {
  poll_with(speaker(true, false, true), 0, 59);
  ASSERT_EQ(model_.status(), core::Status::kPlaying);
  const std::uint32_t seq = model_.seq();
  clock_.set(1000);
  // The body is ignored.
  Response response(post("/api/volume?percent=30", R"({"percent":80})"));
  expect_api_reply(response, 202, R"({"v":1,"command_id":1})");
  const core::CommandQueue::Command* latest = latest_volume(commands_);
  ASSERT_NE(latest, nullptr);
  EXPECT_EQ(latest->kind, core::CommandKind::kVolume);
  EXPECT_EQ(latest->state, core::CommandState::kQueued);
  EXPECT_EQ(latest->volume_percent, 30U);
  EXPECT_EQ(latest->accepted_ms, 1000U);
  EXPECT_FALSE(commands_.in_flight()) << "the handler never sends";

  // The snapshot shows it without its level, and its seq counts it; the
  // level stays the one Spotify reported.
  Response state(get("/api/state"));
  ASSERT_EQ(state.status(), 200);
  EXPECT_EQ(spotify::json_token(state.body(), "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"queued","error":null})");
  EXPECT_EQ(spotify::json_token(state.body(), "$.seq"), std::to_string(seq + 1));
  EXPECT_EQ(spotify::json_token(state.body(), "$.volume"), R"({"supported":true,"percent":59})");
  EXPECT_EQ(spotify::json_token(state.body(), "$.commands.transport"), "null");
}

TEST_F(ConsoleServerTest, VolumeLevelIsUrlDecodedDigitsFrom0To100) {
  poll_with(speaker(true, false, true), 0, 59);
  struct Edge {
    std::string_view value;
    unsigned level;
  };
  std::uint32_t id = 0;
  for (const Edge& edge : {Edge{"0", 0}, Edge{"100", 100}, Edge{"007", 7}, Edge{"%33%30", 30}}) {
    SCOPED_TRACE(edge.value);
    ++id;
    Response response(post("/api/volume?percent=" + std::string(edge.value)));
    expect_api_reply(response, 202, R"({"v":1,"command_id":)" + std::to_string(id) + "}");
    ASSERT_NE(latest_volume(commands_), nullptr);
    EXPECT_EQ(latest_volume(commands_)->id, id);
    EXPECT_EQ(latest_volume(commands_)->volume_percent, edge.level);
  }
}

TEST_F(ConsoleServerTest, MalformedVolumeLevelIsABadRequestBeforeAnythingElse) {
  const auto expect_all_bad = [this] {
    for (const std::string_view value :
         {"", "-1", "+5", "%2B5", "5.0", "abc", "101", "999", "0100", "1000", "%zz", "%4", "%00",
          "3%00", "30%25"}) {
      Response response(post("/api/volume?percent=" + std::string(value)));
      expect_api_reply(response, 400, kBadRequest);
    }
    for (const std::string_view target : {"/api/volume", "/api/volume?level=30"}) {
      Response response(post(target));
      expect_api_reply(response, 400, kBadRequest);
    }
  };
  // While starting, with no active device, and while volume can be set.
  expect_all_bad();
  poll_with(speaker(true, false, true), 0, 59);
  expect_all_bad();
  EXPECT_EQ(latest_volume(commands_), nullptr);
  EXPECT_EQ(commands_.revision(), 0U);
}

TEST_F(ConsoleServerTest, VolumeWithoutAnActiveDeviceOrForARestrictedOneIsRefused) {
  poll_with(speaker(false, false, true), 0, 59);
  Response inactive(post("/api/volume?percent=30"));
  expect_api_reply(inactive, 404, kNoActiveDevice);
  poll_with(std::nullopt, 2500);
  Response none(post("/api/volume?percent=30"));
  expect_api_reply(none, 404, kNoActiveDevice);
  poll_with(speaker(true, true, true), 5000, 59);
  Response restricted(post("/api/volume?percent=30"));
  expect_api_reply(restricted, 409, kRestrictedDevice);
  EXPECT_EQ(latest_volume(commands_), nullptr);
}

TEST_F(ConsoleServerTest, VolumeTheActiveDeviceCannotSetOrDoesNotReportIsRefused) {
  poll_with(speaker(true, false, false), 0, 50);
  ASSERT_EQ(core::active_device(model_)->supports_volume, false);
  Response unsupported(post("/api/volume?percent=30"));
  expect_api_reply(unsupported, 409, kVolumeUnsupported);
  poll_with(speaker(true, false, true), 2500, std::nullopt);
  ASSERT_TRUE(model_.volume().supported);
  Response unknown(post("/api/volume?percent=30"));
  expect_api_reply(unknown, 409, kVolumeUnsupported);
  EXPECT_EQ(latest_volume(commands_), nullptr);
}

TEST_F(ConsoleServerTest, IdlePausedAndPlayingAcceptVolumeCommands) {
  core::PlayerReply reply;
  reply.kind = core::PlayerReply::Kind::kPlayback;
  reply.device = speaker(true, false, true);
  reply.volume_percent = 59;
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_finished(reply, 0, 0);  // Nothing loaded: idle.
  ASSERT_EQ(model_.status(), core::Status::kIdle);
  Response idle(post("/api/volume?percent=30"));
  expect_api_reply(idle, 202, R"({"v":1,"command_id":1})");

  reply.track.emplace().duration_ms = 1000;
  poller_.poll_sent(2500);
  poller_.poll_finished(reply, 2500, 0);
  ASSERT_EQ(model_.status(), core::Status::kPaused);
  Response paused(post("/api/volume?percent=0"));
  expect_api_reply(paused, 202, R"({"v":1,"command_id":2})");

  poll_with(speaker(true, false, true), 5000, 59);
  ASSERT_EQ(model_.status(), core::Status::kPlaying);
  Response playing(post("/api/volume?percent=100"));
  expect_api_reply(playing, 202, R"({"v":1,"command_id":3})");
  EXPECT_EQ(latest_volume(commands_)->volume_percent, 100U);
}

TEST_F(ConsoleServerTest, OnlyPostQueuesAVolumeCommand) {
  poll_with(speaker(true, false, true), 0, 59);
  for (const std::string_view method : {"GET", "PUT", "DELETE"}) {
    Response response(request(method, "/api/volume?percent=30"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target :
       {"/api/volume/?percent=30", "/api/volumes?percent=30", "/api/mute"}) {
    Response response(post(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  EXPECT_EQ(latest_volume(commands_), nullptr);
  EXPECT_EQ(commands_.revision(), 0U);
}

// The status rules for a volume command, from each boot status that the
// device poll leaves alone, with a device listed but none active.
class ConsoleVolumeStatusTest : public ConsoleServerTest,
                                public ::testing::WithParamInterface<DeviceStatusCase> {
 protected:
  ConsoleVolumeStatusTest() : ConsoleServerTest(GetParam().status) {}
};

TEST_P(ConsoleVolumeStatusTest, AnswersAsAd5Says) {
  const DeviceStatusCase& c = GetParam();
  list_devices({"device-a"});
  ASSERT_EQ(model_.status(), c.status) << "a device poll never changes the status";
  Response response(post("/api/volume?percent=30"));
  expect_api_reply(response, c.http_status, c.body);
  EXPECT_EQ(response.header("Retry-After"), c.retry_after);
  EXPECT_EQ(latest_volume(commands_), nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    Statuses, ConsoleVolumeStatusTest,
    ::testing::Values(
        DeviceStatusCase{core::Status::kStarting, 503, kStarting, "<none>"},
        DeviceStatusCase{core::Status::kUnprovisioned, 503, kUnprovisioned, "<none>"},
        DeviceStatusCase{core::Status::kAuthExpired, 503, kAuthExpired, "<none>"},
        DeviceStatusCase{core::Status::kOffline, 503, kOffline, "<none>"},
        DeviceStatusCase{core::Status::kRateLimited, 429, kRateLimited, "0"},
        DeviceStatusCase{core::Status::kNoActiveDevice, 404, kNoActiveDevice, "<none>"},
        DeviceStatusCase{core::Status::kSpotifyUnavailable, 404, kNoActiveDevice, "<none>"}),
    status_case_name);

// --- Sync ----------------------------------------------------------------------

constexpr std::string_view kSynced = R"({"v":1})";

// With a read at 0 and both polls sent then, a Sync at 1000 cannot make either
// kind due before its 2.5 s send-to-send floor.
TEST_F(ConsoleServerTest, SyncRespectsTheMinimumGapAndChangesNothingElse) {
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  ASSERT_EQ(poller_.next_due(1000), core::Poller::Due::kNone);
  const std::uint32_t seq = model_.seq();
  clock_.set(1000);
  // The query and the body are ignored.
  Response response(post("/api/sync?id=device-a", R"({"kind":"next"})"));
  expect_api_reply(response, 202, kSynced);
  EXPECT_FALSE(poller_.poll_due(1000));
  EXPECT_FALSE(poller_.devices_due(1000));
  EXPECT_EQ(poller_.next_due(1000), core::Poller::Due::kNone);
  EXPECT_EQ(poller_.next_due(2500), core::Poller::Due::kDevices)
      << "the device poll goes first at the gap boundary";
  EXPECT_EQ(commands_.revision(), 0U) << "a Sync queues nothing";
  EXPECT_EQ(model_.seq(), seq);
}

TEST_F(ConsoleServerTest, SyncIsNotARead) {
  // Before any read: accepted, and nothing due.
  clock_.set(5000);
  Response first(post("/api/sync"));
  expect_api_reply(first, 202, kSynced);
  EXPECT_EQ(poller_.next_due(5000), core::Poller::Due::kNone);

  // Nor once the last read, at 0, is more than 60 s old.
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  const std::uint64_t late_ms = core::Poller::kReaderWindowMs + 1000;
  clock_.set(late_ms);
  Response late(post("/api/sync"));
  expect_api_reply(late, 202, kSynced);
  EXPECT_EQ(poller_.next_due(late_ms), core::Poller::Due::kNone);
}

TEST_F(ConsoleServerTest, SyncOnceAuthorizationExpiredMakesNothingDue) {
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  poller_.authorization_expired();
  clock_.set(1000);
  Response response(post("/api/sync"));
  expect_api_reply(response, 202, kSynced);
  for (const std::uint64_t now_ms : {std::uint64_t{1000}, std::uint64_t{20000}}) {
    EXPECT_EQ(poller_.next_due(now_ms), core::Poller::Due::kNone) << now_ms;
  }
}

TEST_F(ConsoleServerTest, OnlyPostAsksForASync) {
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  clock_.set(1000);
  for (const std::string_view method : {"GET", "PUT", "DELETE"}) {
    Response response(request(method, "/api/sync"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target : {"/api/sync/", "/api/syncs", "/api/refresh"}) {
    Response response(post(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  EXPECT_EQ(poller_.next_due(1000), core::Poller::Due::kNone) << "nothing is due";
}

// --- Diagnostics -------------------------------------------------------------------

// The report the Design Notes show, for the known platform facts, two
// outcomes and two log entries, while rate limited at 61234 after two failed
// playback polls.
constexpr std::string_view kReport =
    R"({"v":1,"uptime_ms":61234,"reset_reason":"power_on","wifi":"online","sntp":"synced",)"
    R"("spotify":"rate_limited","backoff":{"rate_limit":{"failures":1,"retry_in_ms":7000},)"
    R"("time_sync":{"failures":0,"retry_in_ms":0},"token":{"failures":0,"retry_in_ms":0},)"
    R"("playback":{"failures":2,"retry_in_ms":0},"devices":{"failures":0,"retry_in_ms":0}},)"
    R"("memory":{"static_bytes":41136,"stack_high_water_bytes":2304,)"
    R"("heap_high_water_bytes":98304,"heap_in_use_bytes":61440},)"
    R"("connections":{"inbound":1,"outbound":1},)"
    R"("upstream":[{"at_ms":1200,"method":"GET","path":"/v1/me/player","status":200,)"
    R"("failure":null,"duration_ms":100},)"
    R"({"at_ms":11300,"method":"GET","path":"/v1/me/player/devices","status":null,)"
    R"("failure":"timeout","duration_ms":10000}],)"
    R"("log":[{"at_ms":0,"level":"info","text":"spotify token renewed"},)"
    R"({"at_ms":11300,"level":"warn","text":"spotify device poll failed reason=timeout"}]})";

TEST_F(ConsoleServerTest, DiagReportsThePlatformTheOutcomesAndTheLogAndIsNotARead) {
  poll_with(speaker(true, false));  // Playing, read and polled at 0.
  poller_.poll_sent(2500);
  poller_.poll_failed(2500, 0);
  poller_.poll_sent(5000);
  poller_.poll_failed(5000, 0);
  poller_.rate_limited(8, 60234, 0);
  outcomes_.record(1200, "GET", "/v1/me/player?market=from_token&additional_types=track", 200,
                   core::UpstreamFailure::kNone, 100);
  outcomes_.record(11300, "GET", "/v1/me/player/devices", 0, core::UpstreamFailure::kTimeout,
                   10000);
  ring_.append(0, core::LogLevel::kInfo, "spotify token renewed");
  ring_.append(11300, core::LogLevel::kWarn, "spotify device poll failed reason=timeout");
  const std::uint32_t seq = model_.seq();
  clock_.set(61234);
  // The query is ignored.
  for (const std::string_view target : {"/api/diag", "/api/diag?verbose=1"}) {
    SCOPED_TRACE(target);
    Response response(get(target));
    expect_api_reply(response, 200, kReport);
  }
  EXPECT_EQ(poller_.next_due(61234), core::Poller::Due::kNone)
      << "a report is not a read, so no poll is due once the last read is 60 s old";
  EXPECT_EQ(commands_.revision(), 0U) << "a report queues nothing";
  EXPECT_EQ(model_.seq(), seq);
}

TEST_F(ConsoleServerTest, DiagBeforeAnythingHappenedHasEmptyListsAndWhatThePlatformSays) {
  diag_.value = PlatformFacts{"unknown", "off", false, 0, core::MemoryMarks{}};
  clock_.set(5);
  Response response(get("/api/diag"));
  expect_api_reply(
      response, 200,
      R"({"v":1,"uptime_ms":5,"reset_reason":"unknown","wifi":"off","sntp":"waiting",)"
      R"("spotify":"starting","backoff":{"rate_limit":{"failures":0,"retry_in_ms":0},)"
      R"("time_sync":{"failures":0,"retry_in_ms":0},"token":{"failures":0,"retry_in_ms":0},)"
      R"("playback":{"failures":0,"retry_in_ms":0},"devices":{"failures":0,"retry_in_ms":0}},)"
      R"("memory":{"static_bytes":0,"stack_high_water_bytes":0,)"
      R"("heap_high_water_bytes":0,"heap_in_use_bytes":0},)"
      R"("connections":{"inbound":1,"outbound":0},"upstream":[],"log":[]})");
  EXPECT_EQ(poller_.next_due(5), core::Poller::Due::kNone) << "a report is not a read";
}

// The I/O matrix's diag row, first half: a 429 with Retry-After: 8 at 3500,
// read at 4500. The poll's own schedule shows nothing, since a 429 is no
// poll failure.
TEST_F(ConsoleServerTest, DiagBackoffCountsTheRateLimitWaitDown) {
  poll_with(speaker(true, false));
  core::PlayerReply reply;
  reply.kind = core::PlayerReply::Kind::kRateLimited;
  reply.retry_after_s = 8;
  poller_.poll_sent(3500);
  poller_.poll_finished(reply, 3500, 0);
  clock_.set(4500);
  Response response(get("/api/diag"));
  ASSERT_EQ(response.status(), 200);
  EXPECT_EQ(spotify::json_token(response.body(), "$.spotify"), R"("rate_limited")");
  EXPECT_EQ(spotify::json_token(response.body(), "$.backoff"),
            R"({"rate_limit":{"failures":1,"retry_in_ms":7000},)"
            R"("time_sync":{"failures":0,"retry_in_ms":0},"token":{"failures":0,"retry_in_ms":0},)"
            R"("playback":{"failures":0,"retry_in_ms":0},)"
            R"("devices":{"failures":0,"retry_in_ms":0}})");
}

// The second half: two failed playback polls, the second settling at 1000
// with its next poll due at 3500, read at 2000.
TEST_F(ConsoleServerTest, DiagBackoffCountsAFailingPollDown) {
  poller_.state_read(0);
  poller_.poll_sent(0);
  poller_.poll_failed(0, 0);
  poller_.poll_sent(1000);
  poller_.poll_failed(1000, 0);
  clock_.set(2000);
  Response response(get("/api/diag"));
  ASSERT_EQ(response.status(), 200);
  EXPECT_EQ(spotify::json_token(response.body(), "$.backoff"),
            R"({"rate_limit":{"failures":0,"retry_in_ms":0},)"
            R"("time_sync":{"failures":0,"retry_in_ms":0},"token":{"failures":0,"retry_in_ms":0},)"
            R"("playback":{"failures":2,"retry_in_ms":1500},)"
            R"("devices":{"failures":0,"retry_in_ms":0}})");
}

// The time sync comes from the platform and the renewal from the token
// manager; a schedule whose next attempt is due already shows 0, never less.
TEST_F(ConsoleServerTest, DiagBackoffShowsTheTimeSyncAndTheRenewalAndNeverGoesBelowZero) {
  diag_.value.time_sync = core::RetryState{3, 9000};
  tokens_.refresh_started(500);
  ASSERT_EQ(tokens_.refresh_finished(core::TokenManager::Reply{}, 500, 0),
            core::TokenManager::Renewal::kFailed);  // Retried at 1500.
  poller_.devices_sent(0);
  poller_.devices_failed(0, 0);  // Next due at 10000.
  clock_.set(2000);
  Response response(get("/api/diag"));
  ASSERT_EQ(response.status(), 200);
  EXPECT_EQ(spotify::json_token(response.body(), "$.backoff.time_sync"),
            R"({"failures":3,"retry_in_ms":7000})");
  EXPECT_EQ(spotify::json_token(response.body(), "$.backoff.token"),
            R"({"failures":1,"retry_in_ms":0})");
  EXPECT_EQ(spotify::json_token(response.body(), "$.backoff.devices"),
            R"({"failures":1,"retry_in_ms":8000})");
}

// A wait that ended since the last main-loop pass never shows: each answer
// republishes the status first.
TEST_F(ConsoleServerTest, AnAnswerAfterTheWaitEndedShowsThePlaybackStatusBeforeAnyLoopPass) {
  poll_with(speaker(true, false));  // Playing, read and polled at 0.
  poller_.rate_limited(8, 1000, 0);  // Ends at 9000.
  clock_.set(8999);
  Response refused(post("/api/next"));
  ASSERT_EQ(refused.status(), 429);
  EXPECT_EQ(refused.header("Retry-After"), "1");

  clock_.set(9000);
  ASSERT_EQ(model_.status(), core::Status::kRateLimited) << "no loop pass since the wait ended";
  Response state(get("/api/state"));
  ASSERT_EQ(state.status(), 200);
  EXPECT_EQ(spotify::json_token(state.body(), "$.status"), R"("playing")");
  EXPECT_EQ(spotify::json_token(state.body(), "$.retry_after_s"), "0");
  Response accepted(post("/api/next"));
  expect_api_reply(accepted, 202, R"({"v":1,"command_id":1})");
}

TEST_F(ConsoleServerTest, DiagEscapesLogTextAndPrintsAnEmptyMessage) {
  ring_.append(7, core::LogLevel::kError, R"(say "hi" \ bye)");
  ring_.append(8, core::LogLevel::kWarn, "");
  Response response(get("/api/diag"));
  ASSERT_EQ(response.status(), 200);
  EXPECT_EQ(spotify::json_token(response.body(), "$.log"),
            R"([{"at_ms":7,"level":"error","text":"say \"hi\" \\ bye"},)"
            R"({"at_ms":8,"level":"warn","text":""}])");
}

TEST_F(ConsoleServerTest, DiagCountsEveryInboundConnectionWithTheOneAsking) {
  RawClient& other = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 1; }));
  Response response(get("/api/diag"));
  EXPECT_EQ(spotify::json_token(response.body(), "$.connections"), R"({"inbound":2,"outbound":1})");
  EXPECT_FALSE(other.closed);
}

TEST_F(ConsoleServerTest, OnlyGetAsksForTheReport) {
  for (const std::string_view method : {"POST", "PUT", "DELETE"}) {
    Response response(request(method, "/api/diag", "Content-Length: 0\r\n"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target : {"/api/diag/", "/api/diags", "/api/diagnostics"}) {
    Response response(get(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  EXPECT_EQ(poller_.next_due(0), core::Poller::Due::kNone) << "nothing is due";
}

// --- Debug hang ------------------------------------------------------------------

constexpr std::string_view kHangRequest =
    "POST /api/debug/hang HTTP/1.1\r\nHost: picoloco.local\r\n"
    "X-PicoLoco-Request: 1\r\nContent-Length: 0\r\n\r\n";

#ifdef PICOLOCO_DEBUG_BUILD

// AD-11's watchdog check, in a Debug build: the query and the body are
// ignored, and nothing but the hang changes.
TEST_F(ConsoleServerTest, DebugHangAnswers202AndChangesNothingElse) {
  list_devices({"device-a"});
  poll_with(speaker(true, false));
  ASSERT_EQ(poller_.next_due(1000), core::Poller::Due::kNone);
  const std::uint32_t seq = model_.seq();
  clock_.set(1000);
  Response response(post("/api/debug/hang?id=device-a", R"({"kind":"next"})"));
  expect_api_reply(response, 202, R"({"v":1})");
  EXPECT_EQ(commands_.revision(), 0U) << "a hang queues nothing";
  EXPECT_EQ(poller_.next_due(1000), core::Poller::Due::kNone) << "a hang is not a read";
  EXPECT_EQ(model_.seq(), seq);
}

// The hang is requested once the connection that asked has closed, after its
// answer, and then for good; the server itself carries on until main() hangs.
TEST_F(ConsoleServerTest, DebugHangIsRequestedOnceItsConnectionClosesAndForGood) {
  EXPECT_FALSE(server_.hang_requested());
  RawClient& client = connect();
  client.send(kHangRequest);
  ASSERT_TRUE(poll_until([&] { return client.closed; }));
  Response response(client.received);
  expect_api_reply(response, 202, R"({"v":1})");
  EXPECT_TRUE(server_.hang_requested());
  EXPECT_EQ(server_.open_connections(), 0U);

  Response state(get("/api/state"));
  EXPECT_EQ(state.status(), 200);
  EXPECT_TRUE(server_.hang_requested());
}

// The request was whole, so a client that drops before reading the answer
// still gets its hang.
TEST_F(ConsoleServerTest, DebugHangIsRequestedWhenTheClientDropsEarly) {
  RawClient& client = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 1; }));
  client.send(kHangRequest);
  client.close();
  ASSERT_TRUE(poll_until([&] { return client.closed && server_.open_connections() == 0; }));
  EXPECT_TRUE(server_.hang_requested());
}

// Not while the connection that asked is still open: the latch is on close,
// once its answer has gone out.
TEST_F(ConsoleServerTest, DebugHangIsNotRequestedWhileItsConnectionIsOpen) {
  RawClient& client = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 1; }));
  client.send(kHangRequest);
  ASSERT_TRUE(poll_until([&] { return server_.hang_requested(); }));
  EXPECT_EQ(server_.open_connections(), 0U);
}

// Neither a request cut short in its head nor one cut short in its body asks
// for anything; Mongoose hands the second over only as its connection closes.
TEST_F(ConsoleServerTest, DebugHangPartialRequestsLeaveItFalse) {
  for (const std::string_view partial :
       {std::string_view("POST /api/debug/hang HTTP/1.1\r\nHost: picoloco.local\r\n"),
        std::string_view("POST /api/debug/hang HTTP/1.1\r\nHost: picoloco.local\r\n"
                         "Content-Length: 10\r\n\r\n{}")}) {
    RawClient& client = connect();
    ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 1; }));
    client.send(partial);
    client.close();
    ASSERT_TRUE(poll_until([&] { return client.closed && server_.open_connections() == 0; }))
        << partial;
    EXPECT_FALSE(server_.hang_requested()) << partial;
  }
}

// Only POST on exactly that path asks for the hang; anything else gets its
// usual answer, the packed files' 404 for the rest of the path.
TEST_F(ConsoleServerTest, DebugHangOnlyPostOnItsPathAsksForIt) {
  for (const std::string_view method : {"GET", "PUT", "DELETE"}) {
    Response response(request(method, "/api/debug/hang", "Content-Length: 0\r\n"));
    ASSERT_TRUE(response.parsed()) << response.text();
    EXPECT_EQ(response.status(), 404) << method;
    EXPECT_EQ(response.header("Cache-Control"), "no-cache") << method;
  }
  for (const std::string_view target :
       {"/api/debug/hang/x", "/api/debug/hang/", "/api/debug/hangs", "/api/debug", "/api/hang"}) {
    Response response(post(target));
    EXPECT_EQ(response.status(), 404) << target;
  }
  Response state(get("/api/state"));
  EXPECT_EQ(state.status(), 200);
  Response sync(post("/api/sync"));
  expect_api_reply(sync, 202, kSynced);
  Response diag(get("/api/diag"));
  EXPECT_EQ(diag.status(), 200);
  EXPECT_FALSE(server_.hang_requested());
}

#else

// Any other build compiles the route out: the packed files' 404, and no hang.
TEST_F(ConsoleServerTest, DebugHangIsNotInThisBuild) {
  RawClient& client = connect();
  client.send(kHangRequest);
  ASSERT_TRUE(poll_until([&] { return client.closed; }));
  Response response(client.received);
  ASSERT_TRUE(response.parsed()) << response.text();
  EXPECT_EQ(response.status(), 404);
  EXPECT_EQ(response.header("Cache-Control"), "no-cache");
  EXPECT_EQ(server_.open_connections(), 0U);
  EXPECT_FALSE(server_.hang_requested());

  Response state(get("/api/state"));
  EXPECT_EQ(state.status(), 200) << "the server carries on";
  EXPECT_FALSE(server_.hang_requested());
}

#endif

constexpr std::string_view kPlayerTarget = "/v1/me/player?market=from_token&additional_types=track";
constexpr std::string_view kDevicesTarget = "/v1/me/player/devices";
// A device poll's reply that lists nothing, so the device list is only the
// playback poll's device.
constexpr std::string_view kNoDevices = R"({"devices":[]})";
// In devices_list.json: A, the device player_playing.json plays on, and B.
constexpr std::string_view kDeviceA = "0000000000000000000000000000000000000001";
constexpr std::string_view kDeviceB = "0000000000000000000000000000000000000002";
// A track playing on B.
constexpr std::string_view kPlayingOnB =
    R"({"is_playing":true,"progress_ms":1000,"item":null,"device":{)"
    R"("id":"0000000000000000000000000000000000000002","is_active":true,"is_restricted":false,)"
    R"("name":"Placeholder Phone","type":"Smartphone","supports_volume":false,)"
    R"("volume_percent":null}})";

std::string quoted(std::string_view text) { return "\"" + std::string(text) + "\""; }

// player_playing.json with its device's volume at `percent` instead of 59.
std::string playing_at_volume(int percent) {
  std::string text = fixture("player_playing.json");
  const std::string_view from = R"("volume_percent": 59)";
  const std::size_t at = text.find(from);
  EXPECT_NE(at, std::string::npos);
  if (at != std::string::npos) {
    text.replace(at, from.size(), R"("volume_percent": )" + std::to_string(percent));
  }
  return text;
}

// The browser's view of a poll: the state before Spotify answers and after.
// Every request goes through the recording sender, as on the Pico.
class ConsoleEndToEndTest : public ConsoleServerTest {
 protected:
  ConsoleEndToEndTest() { store_.set_config(config_); }

  // One main-loop pass at `now_ms`; returns what it printed.
  std::string loop(std::uint64_t now_ms) {
    clock_.set(now_ms);
    testing::internal::CaptureStdout();
    dispatcher_.poll(true);
    return testing::internal::GetCapturedStdout();
  }

  std::string respond(std::uint64_t now_ms, int status, std::string_view body,
                      std::string_view headers = {}) {
    clock_.set(now_ms);
    testing::internal::CaptureStdout();
    sender_.respond(status, body, headers);
    return testing::internal::GetCapturedStdout();
  }

  // Ends the request in flight at `now_ms` without a response.
  std::string fail(std::uint64_t now_ms, spotify::UpstreamSender::Failure failure) {
    clock_.set(now_ms);
    testing::internal::CaptureStdout();
    sender_.fail(failure);
    return testing::internal::GetCapturedStdout();
  }

  // A token at 0, then a first read at 1000. The device poll goes first and
  // Spotify answers it at 1100 with `devices`; the playback poll follows and
  // is answered at 1200 with a track playing on an active device, A.
  void start_playing(std::string_view devices = kNoDevices) {
    ASSERT_EQ(loop(0), "");
    ASSERT_EQ(respond(0, 200, fixture("token_granted.json")), "picoloco: spotify token renewed\n");
    clock_.set(1000);
    Response first(get("/api/state"));
    ASSERT_EQ(first.status(), 200);
    ASSERT_EQ(loop(1000), "");
    ASSERT_EQ(sender_.sends, 2);
    ASSERT_EQ(sender_.last_target, kDevicesTarget);
    ASSERT_EQ(respond(1100, 200, devices), "");
    ASSERT_EQ(loop(1100), "");
    ASSERT_EQ(sender_.sends, 3);
    ASSERT_EQ(sender_.last_target, kPlayerTarget);
    ASSERT_EQ(respond(1200, 200, fixture("player_playing.json")), "");
    ASSERT_EQ(model_.status(), core::Status::kPlaying);
  }

  // The device poll goes on the loop pass at `now_ms`, and Spotify answers it
  // with `devices`.
  void answer_device_poll(std::uint64_t now_ms, std::string_view devices = kNoDevices) {
    const int sends = sender_.sends;
    ASSERT_EQ(loop(now_ms), "");
    ASSERT_EQ(sender_.sends, sends + 1);
    ASSERT_EQ(sender_.last_method, "GET");
    ASSERT_EQ(sender_.last_target, kDevicesTarget);
    ASSERT_EQ(respond(now_ms, 200, devices), "") << "a successful device poll prints nothing";
  }

  // The snapshot's value at `path`, read at `now_ms`.
  std::string state_at(std::uint64_t now_ms, const char* path) {
    clock_.set(now_ms);
    Response state(get("/api/state"));
    EXPECT_EQ(state.status(), 200);
    return std::string(spotify::json_token(state.body(), path));
  }

  tests::FakeUpstreamSender sender_;
  spotify::RecordingSender recorder_{sender_, outcomes_, clock_};
  tests::FakeConfigStore store_;
  tests::FakeConfigWriter writer_;
  core::UpstreamScheduler scheduler_{tokens_};
  spotify::UpstreamDispatcher dispatcher_{recorder_, scheduler_, tokens_, poller_, commands_,
                                          store_,    writer_,    clock_,  log_};
};

TEST_F(ConsoleEndToEndTest, AReadServesTheCacheAndTheNextLoopPassPolls) {
  ASSERT_EQ(loop(0), "");
  ASSERT_EQ(respond(0, 200, fixture("token_granted.json")), "picoloco: spotify token renewed\n");
  ASSERT_EQ(loop(10), "");
  const int sends = sender_.sends;
  ASSERT_EQ(sends, 1);

  // The first read returns the cached snapshot and sends nothing.
  clock_.set(1000);
  Response first(get("/api/state"));
  ASSERT_TRUE(first.parsed()) << first.text();
  EXPECT_EQ(first.status(), 200);
  EXPECT_EQ(first.header("Cache-Control"), "no-store");
  EXPECT_EQ(first.header("Connection"), "close");
  EXPECT_EQ(first.body(),
            R"({"v":1,"status":"starting","seq":0,"age_ms":0,"retry_after_s":0,"track":null,)"
            R"("progress_ms":0,"active_device_id":null,)"
            R"("volume":{"supported":false,"percent":null},)"
            R"("devices":[],"commands":{"transport":null,"volume":null,"device":null}})");
  EXPECT_EQ(sender_.sends, sends) << "a read sent something upstream";

  // The next main-loop passes send the device poll, then the playback poll,
  // and Spotify answers both.
  answer_device_poll(1000);
  ASSERT_EQ(loop(1000), "");
  ASSERT_EQ(sender_.sends, sends + 2);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  EXPECT_EQ(respond(1200, 200, fixture("player_playing.json")), "")
      << "a successful poll prints nothing";

  clock_.set(1700);
  Response second(get("/api/state"));
  ASSERT_TRUE(second.parsed()) << second.text();
  EXPECT_EQ(second.status(), 200);
  EXPECT_EQ(second.header("Content-Type"), "application/json");
  EXPECT_EQ(second.header("Cache-Control"), "no-store");
  EXPECT_EQ(second.header("Connection"), "close");
  EXPECT_EQ(second.body(),
            R"({"v":1,"status":"playing","seq":1,"age_ms":500,"retry_after_s":0,)"
            R"("track":{"title":"Placeholder Track",)"
            R"("artist":"Placeholder Artist One, Placeholder Artist Two",)"
            R"("cover_url":"https://i.scdn.co/image/placeholder-cover-300","duration_ms":713000},)"
            R"("progress_ms":168000,"active_device_id":"0000000000000000000000000000000000000001",)"
            R"("volume":{"supported":true,"percent":59},)"
            R"("devices":[{"id":"0000000000000000000000000000000000000001",)"
            R"("name":"Placeholder Speaker","type":"Speaker","active":true,"restricted":false,)"
            R"("supports_volume":true}],)"
            R"("commands":{"transport":null,"volume":null,"device":null}})");
  EXPECT_EQ(sender_.sends, sends + 2);
  EXPECT_EQ(second.text().find("marker"), std::string::npos) << "the snapshot carries a token";
}

// AC 2: a Next is accepted, queued, sent and done while the track is
// unchanged; bounded forced polls show the new track.
TEST_F(ConsoleEndToEndTest, NextIsAcceptedThenSentThenDoneThenPolledAtOnce) {
  start_playing();
  clock_.set(1300);
  Response accepted(post("/api/next"));
  expect_api_reply(accepted, 202, R"({"v":1,"command_id":1})");
  EXPECT_EQ(sender_.sends, 3) << "the handler sent something upstream";
  EXPECT_EQ(state_at(1400, "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"queued","error":null})");

  ASSERT_EQ(loop(1500), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_method, "POST");
  EXPECT_EQ(sender_.last_target, "/v1/me/player/next");
  EXPECT_EQ(state_at(1600, "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"sent","error":null})");

  ASSERT_EQ(respond(1700, 204, ""), "") << "a command that succeeds prints nothing";
  EXPECT_EQ(state_at(1800, "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"done","error":null})");
  EXPECT_EQ(state_at(1800, "$.track.title"), R"("Placeholder Track")") << "done is no change yet";

  // Forced sends wait 2.5 s from each kind's previous send.
  ASSERT_EQ(loop(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  ASSERT_EQ(loop(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(3500, 200, kNoDevices), "");
  ASSERT_EQ(loop(3600), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3700, 200, fixture("player_no_images.json")), "");
  EXPECT_EQ(state_at(3800, "$.track.title"), R"("Placeholder Track Without Art")");
  EXPECT_EQ(state_at(3800, "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"done","error":null})");
}

TEST_F(ConsoleEndToEndTest, ANewerNextSupersedesAQueuedOneAndOnlyItIsSent) {
  start_playing();
  clock_.set(1300);
  Response first(post("/api/next"));
  expect_api_reply(first, 202, R"({"v":1,"command_id":1})");
  Response second(post("/api/next"));
  expect_api_reply(second, 202, R"({"v":1,"command_id":2})");
  EXPECT_EQ(state_at(1400, "$.commands.transport"),
            R"({"id":2,"kind":"next","state":"queued","error":null})");

  ASSERT_EQ(loop(1500), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_target, "/v1/me/player/next");
  ASSERT_EQ(loop(1600), "");
  EXPECT_EQ(sender_.sends, 4) << "one request at a time";
  ASSERT_EQ(respond(1700, 204, ""), "");
  EXPECT_EQ(state_at(1800, "$.commands.transport"),
            R"({"id":2,"kind":"next","state":"done","error":null})");
  ASSERT_EQ(loop(3499), "");
  EXPECT_EQ(sender_.sends, 4) << "the forced refresh respects the send gap";
  ASSERT_EQ(loop(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_method, "GET") << "the superseded next is never sent";
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
}

// AC 3: a transfer to B is accepted, queued, sent and done while A is still
// active; the polls that follow at once show B active.
TEST_F(ConsoleEndToEndTest, TransferIsAcceptedThenSentThenDoneThenShownByThePlaybackPoll) {
  start_playing(fixture("devices_list.json"));
  ASSERT_EQ(state_at(1250, "$.active_device_id"), quoted(kDeviceA));
  ASSERT_EQ(state_at(1250, "$.devices[1].id"), quoted(kDeviceB));
  clock_.set(1300);
  Response accepted(post("/api/device?id=" + std::string(kDeviceB)));
  expect_api_reply(accepted, 202, R"({"v":1,"command_id":1})");
  EXPECT_EQ(sender_.sends, 3) << "the handler sent something upstream";
  EXPECT_EQ(state_at(1400, "$.commands.device"),
            R"({"id":1,"kind":"device","state":"queued","error":null})");

  ASSERT_EQ(loop(1500), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_method, "PUT");
  EXPECT_EQ(sender_.last_target, "/v1/me/player");
  EXPECT_EQ(sender_.last_headers,
            "Authorization: Bearer fake-access-token-marker-1\r\n"
            "Content-Type: application/json\r\n");
  EXPECT_EQ(sender_.last_body,
            R"({"device_ids":["0000000000000000000000000000000000000002"],"play":true})");
  EXPECT_EQ(state_at(1600, "$.commands.device"),
            R"({"id":1,"kind":"device","state":"sent","error":null})");

  ASSERT_EQ(respond(1700, 204, ""), "") << "a transfer that succeeds prints nothing";
  EXPECT_EQ(state_at(1800, "$.commands.device"),
            R"({"id":1,"kind":"device","state":"done","error":null})");
  EXPECT_EQ(state_at(1800, "$.active_device_id"), quoted(kDeviceA)) << "done is no change yet";
  EXPECT_EQ(state_at(1800, "$.devices[1].active"), "false");

  // The bounded forced polls go at their independent 2.5 s boundaries.
  ASSERT_EQ(loop(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  ASSERT_EQ(loop(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(3500, 200, fixture("devices_list.json")), "");
  EXPECT_EQ(state_at(3550, "$.active_device_id"), quoted(kDeviceA));
  ASSERT_EQ(loop(3600), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3700, 200, kPlayingOnB), "");
  EXPECT_EQ(state_at(3800, "$.active_device_id"), quoted(kDeviceB));
  EXPECT_EQ(state_at(3800, "$.devices[0].id"), quoted(kDeviceA));
  EXPECT_EQ(state_at(3800, "$.devices[0].active"), "false");
  EXPECT_EQ(state_at(3800, "$.devices[1].id"), quoted(kDeviceB));
  EXPECT_EQ(state_at(3800, "$.devices[1].active"), "true");
  EXPECT_EQ(state_at(3800, "$.commands.device"),
            R"({"id":1,"kind":"device","state":"done","error":null})");
}

// AC 3: a volume command for 30 is accepted, queued, sent and done while the
// level is still 59; bounded forced polls then show 30.
TEST_F(ConsoleEndToEndTest, VolumeIsAcceptedThenSentThenDoneThenShownByThePlaybackPoll) {
  start_playing();
  ASSERT_EQ(state_at(1250, "$.volume"), R"({"supported":true,"percent":59})");
  clock_.set(1300);
  Response accepted(post("/api/volume?percent=30"));
  expect_api_reply(accepted, 202, R"({"v":1,"command_id":1})");
  EXPECT_EQ(sender_.sends, 3) << "the handler sent something upstream";
  EXPECT_EQ(state_at(1400, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"queued","error":null})");

  ASSERT_EQ(loop(1500), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_method, "PUT");
  EXPECT_EQ(sender_.last_target, "/v1/me/player/volume?volume_percent=30");
  EXPECT_EQ(sender_.last_headers, "Authorization: Bearer fake-access-token-marker-1\r\n");
  EXPECT_EQ(sender_.last_body, "");
  EXPECT_EQ(state_at(1600, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"sent","error":null})");

  ASSERT_EQ(respond(1700, 204, ""), "") << "a volume command that succeeds prints nothing";
  EXPECT_EQ(state_at(1800, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"done","error":null})");
  EXPECT_EQ(state_at(1800, "$.volume.percent"), "59") << "done is no change yet";

  // The forced device and playback polls honor their send-to-send gaps.
  ASSERT_EQ(loop(3499), "");
  EXPECT_EQ(sender_.sends, 4);
  ASSERT_EQ(loop(3500), "");
  ASSERT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(3500, 200, kNoDevices), "");
  EXPECT_EQ(state_at(3550, "$.volume.percent"), "59");
  ASSERT_EQ(loop(3600), "");
  ASSERT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3700, 200, playing_at_volume(30)), "");
  EXPECT_EQ(state_at(3800, "$.volume"), R"({"supported":true,"percent":30})");
  EXPECT_EQ(state_at(3800, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"done","error":null})");
}

// AC 4: while a console reads the state, a device poll goes 10 s after the
// last one settled, and no read ever sends anything upstream.
TEST_F(ConsoleEndToEndTest, ADevicePollGoes10sAfterTheLastAndNoReadSendsAnything) {
  start_playing();  // The device poll settled at 1100.
  for (std::uint64_t now_ms = 1300; now_ms < 11100; now_ms += 700) {
    const int sends = sender_.sends;
    clock_.set(now_ms);
    Response state(get("/api/state"));
    ASSERT_EQ(state.status(), 200);
    EXPECT_EQ(sender_.sends, sends) << "a read sent something upstream at " << now_ms;
    // Meanwhile the loop sends only the playback polls, every 2.5 s.
    ASSERT_EQ(loop(now_ms), "");
    if (sender_.sends > sends) {
      ASSERT_EQ(sender_.last_target, kPlayerTarget);
      ASSERT_EQ(respond(now_ms, 200, fixture("player_playing.json")), "");
    }
  }
  const int sends = sender_.sends;
  EXPECT_EQ(sends, 6);
  ASSERT_EQ(loop(11099), "");
  EXPECT_EQ(sender_.sends, sends);
  answer_device_poll(11100);
}

// A Sync at 1300 sends nothing itself. Forced sends honor each kind's 2.5 s
// gap from its previous send (1000 for devices, 1100 for playback).
TEST_F(ConsoleEndToEndTest, ASyncSendsNothingItselfAndHonorsBothSendGaps) {
  start_playing();
  clock_.set(1300);
  Response synced(post("/api/sync"));
  expect_api_reply(synced, 202, kSynced);
  EXPECT_EQ(sender_.sends, 3) << "the handler sent something upstream";
  EXPECT_EQ(commands_.revision(), 0U);

  ASSERT_EQ(loop(3499), "");
  EXPECT_EQ(sender_.sends, 3);
  ASSERT_EQ(loop(3500), "");
  ASSERT_EQ(sender_.sends, 4);
  EXPECT_EQ(sender_.last_method, "GET");
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  ASSERT_EQ(respond(3500, 200, kNoDevices), "");
  ASSERT_EQ(loop(3599), "");
  EXPECT_EQ(sender_.sends, 4);
  ASSERT_EQ(loop(3600), "");
  EXPECT_EQ(sender_.sends, 5);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3700, 200, fixture("player_playing.json")), "");

  // The normal playback cadence resumes from the successful response.
  ASSERT_EQ(loop(6199), "");
  EXPECT_EQ(sender_.sends, 5);
  ASSERT_EQ(loop(6200), "");
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// A Sync while the playback poll is in flight is absorbed by that poll; once
// Spotify answers, the device poll proceeds, and playback keeps its normal
// 2.5 s settle-based cadence.
TEST_F(ConsoleEndToEndTest, ASyncDuringThePlaybackPollMergesIntoIt) {
  start_playing();  // The next playback poll is due at 3700.
  ASSERT_EQ(loop(3700), "");
  ASSERT_EQ(sender_.sends, 4);
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  clock_.set(3800);
  Response synced(post("/api/sync"));
  expect_api_reply(synced, 202, kSynced);
  for (std::uint64_t now_ms = 3800; now_ms < 4000; now_ms += 50) {
    ASSERT_EQ(loop(now_ms), "");
    EXPECT_EQ(sender_.sends, 4) << "a request went out at " << now_ms << " with one in flight";
  }

  ASSERT_EQ(respond(4000, 200, fixture("player_playing.json")), "");
  answer_device_poll(4000);
  ASSERT_EQ(loop(6499), "");
  EXPECT_EQ(sender_.sends, 5) << "the in-flight poll absorbed the Sync";
  ASSERT_EQ(loop(6500), "");
  EXPECT_EQ(sender_.sends, 6);
  EXPECT_EQ(sender_.last_target, kPlayerTarget);
}

// The renewal went at 0 and was answered then, the device poll went at 1000
// and was answered at 1100, and the playback poll went at 1100 and was
// answered at 1200; only the renewal logged a line.
TEST_F(ConsoleEndToEndTest, TheReportShowsEachRequestOnItsWayAndTheLinesLogged) {
  start_playing();
  const int sends = sender_.sends;
  clock_.set(1300);
  Response report(get("/api/diag"));
  ASSERT_EQ(report.status(), 200);
  EXPECT_EQ(spotify::json_token(report.body(), "$.upstream"),
            R"([{"at_ms":0,"method":"POST","path":"/api/token","status":200,"failure":null,)"
            R"("duration_ms":0},)"
            R"({"at_ms":1100,"method":"GET","path":"/v1/me/player/devices","status":200,)"
            R"("failure":null,"duration_ms":100},)"
            R"({"at_ms":1200,"method":"GET","path":"/v1/me/player","status":200,"failure":null,)"
            R"("duration_ms":100}])");
  EXPECT_EQ(spotify::json_token(report.body(), "$.log"),
            R"([{"at_ms":0,"level":"info","text":"spotify token renewed"}])");
  EXPECT_EQ(spotify::json_token(report.body(), "$.spotify"), R"("playing")");
  EXPECT_EQ(sender_.sends, sends) << "a report sent something upstream";
  EXPECT_FALSE(sender_.awaiting_callback());
}

// Marker credentials, a rotated refresh token, a command whose target has a
// query and a transfer with a body, and fixture replies: none of it, nor any
// Authorization header, reaches the report.
TEST_F(ConsoleEndToEndTest, TheReportHoldsNoCredentialHeaderQueryOrBody) {
  ASSERT_EQ(loop(0), "");
  ASSERT_EQ(respond(0, 200, fixture("token_granted_rotated.json")),
            "picoloco: spotify token renewed\n");
  ASSERT_EQ(loop(10), "picoloco: refresh token saved\n");
  clock_.set(1000);
  Response first(get("/api/state"));
  ASSERT_EQ(first.status(), 200);
  answer_device_poll(1000, fixture("devices_list.json"));
  ASSERT_EQ(loop(1000), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(1100, 200, fixture("player_playing.json")), "");

  clock_.set(1200);
  Response volume(post("/api/volume?percent=30"));
  ASSERT_EQ(volume.status(), 202);
  ASSERT_EQ(loop(1200), "");
  ASSERT_EQ(sender_.last_target, "/v1/me/player/volume?volume_percent=30");
  ASSERT_EQ(respond(1250, 204, ""), "");
  clock_.set(1300);
  Response transfer(post("/api/device?id=" + std::string(kDeviceB)));
  ASSERT_EQ(transfer.status(), 202);
  ASSERT_EQ(loop(1300), "");
  ASSERT_EQ(sender_.last_method, "PUT");
  ASSERT_NE(sender_.last_body.find("device_ids"), std::string::npos);
  ASSERT_EQ(respond(1350, 204, ""), "");

  clock_.set(1400);
  Response report(get("/api/diag"));
  ASSERT_EQ(report.status(), 200);
  const std::string& text = report.text();
  EXPECT_NE(text.find(R"("path":"/v1/me/player/volume","status":204)"), std::string::npos)
      << text;
  EXPECT_NE(text.find(R"("text":"refresh token saved")"), std::string::npos) << text;
  for (const std::string_view secret :
       {"marker", "Bearer", "Authorization", "?", "volume_percent", "market", "from_token",
        "access_token", "refresh_token", "client", "scope", "Placeholder", "is_playing", "scdn",
        "device_ids", "0000000000", "grant_type"}) {
    EXPECT_EQ(text.find(secret), std::string::npos) << "the report holds " << secret;
  }
}

// A request whose connection drops, and one the sender cannot connect at
// all, both show in the report as connection failures without a status; the
// refused one took no time.
TEST_F(ConsoleEndToEndTest, TheReportShowsConnectionFailuresWithoutAStatus) {
  start_playing();  // The playback poll settled at 1200, so the next goes at 3700.
  ASSERT_EQ(loop(3700), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  clock_.set(3750);
  testing::internal::CaptureStdout();
  sender_.fail(spotify::UpstreamSender::Failure::kConnectionLost);
  ASSERT_EQ(testing::internal::GetCapturedStdout(),
            "picoloco: spotify playback poll failed reason=connection\n");

  // The device poll is due at 11100, before the retried playback poll.
  sender_.result = spotify::UpstreamSender::SendResult::kNoConnection;
  ASSERT_EQ(loop(11100), "picoloco: spotify device poll failed reason=connection\n");
  ASSERT_EQ(sender_.last_target, kDevicesTarget);
  sender_.result = spotify::UpstreamSender::SendResult::kAccepted;

  clock_.set(11200);
  Response report(get("/api/diag"));
  ASSERT_EQ(report.status(), 200);
  EXPECT_EQ(spotify::json_token(report.body(), "$.upstream[3]"),
            R"({"at_ms":3750,"method":"GET","path":"/v1/me/player","status":null,)"
            R"("failure":"connection","duration_ms":50})");
  EXPECT_EQ(spotify::json_token(report.body(), "$.upstream[4]"),
            R"({"at_ms":11100,"method":"GET","path":"/v1/me/player/devices","status":null,)"
            R"("failure":"connection","duration_ms":0})");
  EXPECT_EQ(spotify::json_token(report.body(), "$.upstream[5]"), "") << "nothing else was sent";
}

// The I/O matrix's poll row over HTTP: the playback poll at 3700 gets a 429
// with Retry-After: 8. The snapshot counts the wait down, commands are
// refused with it, the report shows it, nothing goes to Spotify meanwhile,
// and its end brings playing back.
TEST_F(ConsoleEndToEndTest, APollRateLimitCountsDownRefusesCommandsAndEndsWithTheWait) {
  start_playing();  // The playback poll settled at 1200, so the next goes at 3700.
  ASSERT_EQ(loop(3700), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(3700, 429, "", "Retry-After: 8\r\n"),
            "picoloco: spotify playback poll rate limited retry_after_s=8\n");
  EXPECT_EQ(state_at(4200, "$.status"), R"("rate_limited")");
  EXPECT_EQ(state_at(4200, "$.retry_after_s"), "8");
  EXPECT_EQ(state_at(4800, "$.retry_after_s"), "7");
  EXPECT_EQ(state_at(4800, "$.track.title"), R"("Placeholder Track")");

  clock_.set(4200);
  Response refused(post("/api/next"));
  expect_api_reply(refused, 429,
                   R"({"v":1,"error":{"code":"RATE_LIMITED",)"
                   R"("message":"Spotify asked PicoLoco to slow down.","retry_after_s":8}})");
  EXPECT_EQ(refused.header("Retry-After"), "8");
  // A switch of output and a volume change get the same countdown.
  for (const std::string target :
       {"/api/device?id=" + std::string(kDeviceA), std::string("/api/volume?percent=30")}) {
    Response also_refused(post(target));
    expect_api_reply(also_refused, 429,
                     R"({"v":1,"error":{"code":"RATE_LIMITED",)"
                     R"("message":"Spotify asked PicoLoco to slow down.","retry_after_s":8}})");
    EXPECT_EQ(also_refused.header("Retry-After"), "8") << target;
  }
  EXPECT_EQ(commands_.revision(), 0U);
  Response report(get("/api/diag"));
  ASSERT_EQ(report.status(), 200);
  EXPECT_EQ(spotify::json_token(report.body(), "$.backoff.rate_limit"),
            R"({"failures":1,"retry_in_ms":7500})");

  const int sends = sender_.sends;
  for (const std::uint64_t now_ms :
       {std::uint64_t{4200}, std::uint64_t{11100}, std::uint64_t{11699}}) {
    EXPECT_EQ(state_at(now_ms, "$.status"), R"("rate_limited")") << now_ms;
    ASSERT_EQ(loop(now_ms), "") << now_ms;
  }
  EXPECT_EQ(sender_.sends, sends) << "something went to Spotify during the wait";

  // The wait ends at 11700: playing again, and the device poll due since
  // 11100 goes first.
  ASSERT_EQ(loop(11700), "");
  ASSERT_EQ(sender_.sends, sends + 1);
  EXPECT_EQ(sender_.last_target, kDevicesTarget);
  EXPECT_EQ(state_at(11700, "$.status"), R"("playing")");
  EXPECT_EQ(state_at(11700, "$.retry_after_s"), "0");
}

// The I/O matrix's outage and deadline rows over HTTP: a command that is
// never answered fails with UPSTREAM_TIMEOUT at its 10 s deadline, with
// nothing else in flight meanwhile, and the status is spotify_unavailable,
// which still accepts commands; then a lost connection is offline, which
// refuses them; and a usable playback reply ends it.
TEST_F(ConsoleEndToEndTest, ATimeoutIsSpotifyUnavailableAndALostConnectionRefusesCommandsAsOffline) {
  start_playing();
  clock_.set(1300);
  Response accepted(post("/api/next"));
  expect_api_reply(accepted, 202, R"({"v":1,"command_id":1})");
  ASSERT_EQ(loop(1300), "");
  ASSERT_EQ(sender_.last_target, "/v1/me/player/next");
  const int sends = sender_.sends;
  for (const std::uint64_t now_ms : {std::uint64_t{3700}, std::uint64_t{11100}}) {
    ASSERT_EQ(state_at(now_ms, "$.status"), R"("playing")");
    ASSERT_EQ(loop(now_ms), "");
  }
  EXPECT_EQ(sender_.sends, sends) << "something else went while the command was in flight";
  ASSERT_EQ(fail(11300, spotify::UpstreamSender::Failure::kTimeout),
            "picoloco: spotify next command failed reason=timeout\n");
  EXPECT_EQ(state_at(11300, "$.status"), R"("spotify_unavailable")");
  EXPECT_EQ(state_at(11300, "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"failed","error":{"code":"UPSTREAM_TIMEOUT",)"
            R"("message":"Spotify couldn't be reached in time."}})");
  EXPECT_EQ(state_at(11300, "$.track.title"), R"("Placeholder Track")");
  clock_.set(11300);
  Response report(get("/api/diag"));
  EXPECT_EQ(spotify::json_token(report.body(), "$.upstream[3]"),
            R"({"at_ms":11300,"method":"POST","path":"/v1/me/player/next","status":null,)"
            R"("failure":"timeout","duration_ms":10000})");
  Response still_accepted(post("/api/pause"));
  expect_api_reply(still_accepted, 202, R"({"v":1,"command_id":2})");

  // The pause goes next, and its connection drops.
  ASSERT_EQ(loop(11300), "");
  ASSERT_EQ(sender_.last_target, "/v1/me/player/pause");
  ASSERT_EQ(fail(11350, spotify::UpstreamSender::Failure::kConnectionLost),
            "picoloco: spotify pause command failed reason=connection\n");
  EXPECT_EQ(state_at(11400, "$.status"), R"("offline")");
  clock_.set(11400);
  Response refused(post("/api/play"));
  expect_api_reply(refused, 503, kOffline);

  // The polls go, and only the playback poll's usable reply ends the outage.
  answer_device_poll(11400);
  EXPECT_EQ(state_at(11450, "$.status"), R"("offline")");
  ASSERT_EQ(loop(11450), "");
  ASSERT_EQ(sender_.last_target, kPlayerTarget);
  ASSERT_EQ(respond(11500, 200, fixture("player_playing.json")), "");
  EXPECT_EQ(state_at(11500, "$.status"), R"("playing")");
}

}  // namespace
}  // namespace picoloco::adapters::http
