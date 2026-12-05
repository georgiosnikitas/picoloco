// The console server over loopback: the packed assets generated from web/,
// the connection cap, and an end-to-end state read through a real Poller,
// model and dispatcher with a fake upstream sender.

#include "adapters/http/console_server.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

#include "adapters/http/web_files.hpp"
#include "adapters/spotify/upstream_dispatcher.hpp"
#include "core/playback_model.hpp"
#include "core/poller.hpp"
#include "core/provisioned_config.hpp"
#include "core/status.hpp"
#include "core/token_manager.hpp"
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
  ConsoleServerTest() {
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

  // Sends one request on a new connection and waits for the server to answer
  // and close it.
  std::string request(std::string_view method, std::string_view target,
                      std::string_view headers = kGzip) {
    RawClient& client = connect();
    client.send(std::string(method) + " " + std::string(target) +
                " HTTP/1.1\r\nHost: picoloco.local\r\n" + std::string(headers) + "\r\n");
    EXPECT_TRUE(poll_until([&] { return client.closed; })) << "the server kept the connection";
    return client.received;
  }

  std::string get(std::string_view target, std::string_view headers = kGzip) {
    return request("GET", target, headers);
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
  core::Poller poller_{model_, core::Status::kStarting};
  ConsoleServer server_{mgr_, model_, poller_, clock_};
  bool started_ = false;
  std::deque<RawClient> clients_;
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
    } else if (target.ends_with(".mjs")) {
      type = "text/javascript; charset=utf-8";
    }
    SCOPED_TRACE(target);
    Response response(get(target));
    expect_asset(response, path, type);
  }
  EXPECT_FALSE(packed("/web/console.css.gz").empty());
  EXPECT_FALSE(packed("/web/app.mjs.gz").empty());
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

TEST_F(ConsoleServerTest, ASeventhConnectionIsClosedOnAcceptAndTheOthersCarryOn) {
  std::array<RawClient*, ConsoleServer::kMaxConnections> six{};
  for (RawClient*& client : six) {
    client = &connect();
  }
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  RawClient& seventh = connect();
  ASSERT_TRUE(poll_until([&] { return seventh.closed; }));
  EXPECT_TRUE(seventh.received.empty());
  EXPECT_EQ(server_.open_connections(), 6U);
  for (const RawClient* client : six) {
    EXPECT_FALSE(client->closed);
  }

  // One of the six is still served, and its slot frees once it closes.
  six[0]->send("GET /api/state HTTP/1.1\r\nHost: picoloco.local\r\n\r\n");
  ASSERT_TRUE(poll_until([&] { return six[0]->closed; }));
  Response response(six[0]->received);
  EXPECT_EQ(response.status(), 200);
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 5; }));
  RawClient& replacement = connect();
  ASSERT_TRUE(poll_until([&] { return server_.open_connections() == 6; }));
  EXPECT_FALSE(replacement.closed);
}

// The browser's view of a poll: the state before Spotify answers and after.
class ConsoleEndToEndTest : public ConsoleServerTest {
 protected:
  ConsoleEndToEndTest() {
    core::ProvisionedConfig config;
    EXPECT_TRUE(config.wifi_ssid.assign("ssid"));
    EXPECT_TRUE(config.wifi_password.assign("password"));
    EXPECT_TRUE(config.client_id.assign("client-id-marker-0"));
    EXPECT_TRUE(config.refresh_token.assign("refresh-token-marker-0"));
    store_.set_config(config);
    tokens_.emplace(config);
    scheduler_.emplace(*tokens_);
    dispatcher_.emplace(sender_, *scheduler_, *tokens_, poller_, store_, writer_, clock_);
  }

  // One main-loop pass at `now_ms`; returns what it printed.
  std::string loop(std::uint64_t now_ms) {
    clock_.set(now_ms);
    testing::internal::CaptureStdout();
    dispatcher_->poll(true);
    return testing::internal::GetCapturedStdout();
  }

  std::string respond(std::uint64_t now_ms, int status, std::string_view body) {
    clock_.set(now_ms);
    testing::internal::CaptureStdout();
    sender_.respond(status, body);
    return testing::internal::GetCapturedStdout();
  }

  tests::FakeUpstreamSender sender_;
  tests::FakeConfigStore store_;
  tests::FakeConfigWriter writer_;
  std::optional<core::TokenManager> tokens_;
  std::optional<core::UpstreamScheduler> scheduler_;
  std::optional<spotify::UpstreamDispatcher> dispatcher_;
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

  // The next main-loop pass sends the poll, and Spotify answers it.
  ASSERT_EQ(loop(1000), "");
  ASSERT_EQ(sender_.sends, sends + 1);
  EXPECT_EQ(sender_.last_target, "/v1/me/player?market=from_token&additional_types=track");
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
  EXPECT_EQ(sender_.sends, sends + 1);
  EXPECT_EQ(second.text().find("marker"), std::string::npos) << "the snapshot carries a token";
}

}  // namespace
}  // namespace picoloco::adapters::http
