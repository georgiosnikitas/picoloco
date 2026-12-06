// The playback and device polls' reply parsing, against the fixtures in
// tests/fixtures/spotify/player_*.json and devices_*.json, and the requests
// for player commands. The fixtures follow Spotify's documented Get Playback
// State and Get Available Devices responses and hold only placeholder values.

#include "adapters/spotify/player_endpoint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "core/command.hpp"
#include "core/devices_reply.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "fakes/fake_upstream_sender.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Kind = core::PlayerReply::Kind;

constexpr std::string_view kDeviceId = "0000000000000000000000000000000000000001";

std::string fixture(std::string_view name) {
  const std::string path = std::string(PICOLOCO_FIXTURES_DIR) + "/spotify/" + std::string(name);
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open()) << path;
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

// A playing track with `images` as its album's images.
std::string with_images(std::string_view images) {
  return R"({"is_playing":true,"progress_ms":0,"item":{"type":"track","name":"T",)"
         R"("album":{"images":)" +
         std::string(images) + "}}}";
}

std::string image(int width, std::string_view url) {
  return R"({"height":)" + std::to_string(width) + R"(,"url":")" + std::string(url) +
         R"(","width":)" + std::to_string(width) + "}";
}

class PlayerEndpointTest : public ::testing::Test {
 protected:
  const core::PlayerReply& parse(int status, std::string_view body, std::string_view headers = {}) {
    const tests::HttpResponse response(status, body, headers);
    EXPECT_TRUE(response.parsed());
    parse_player_reply(response.message(), reply_);
    return reply_;
  }

  const core::PlayerReply& parse_fixture(std::string_view name) {
    return parse(200, fixture(name));
  }

  std::string cover_for(std::string_view images) {
    const core::PlayerReply& reply = parse(200, with_images(images));
    EXPECT_TRUE(reply.track);
    return reply.track ? std::string(reply.track->cover_url.view()) : std::string("<no track>");
  }

  core::PlayerReply reply_;
};

TEST_F(PlayerEndpointTest, TargetAsksForTracksInTheAccountsMarket) {
  EXPECT_EQ(kPlayerTarget, "/v1/me/player?market=from_token&additional_types=track");
}

TEST_F(PlayerEndpointTest, PlayingTrack) {
  const core::PlayerReply& reply = parse_fixture("player_playing.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  EXPECT_TRUE(reply.is_playing);
  EXPECT_EQ(reply.progress_ms, 168000U);
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->title.view(), "Placeholder Track");
  EXPECT_EQ(reply.track->artist.view(), "Placeholder Artist One, Placeholder Artist Two");
  EXPECT_EQ(reply.track->cover_url.view(), "https://i.scdn.co/image/placeholder-cover-300");
  EXPECT_EQ(reply.track->duration_ms, 713000U);
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->id.view(), kDeviceId);
  EXPECT_EQ(reply.device->name.view(), "Placeholder Speaker");
  EXPECT_EQ(reply.device->type.view(), "Speaker");
  EXPECT_TRUE(reply.device->active);
  EXPECT_FALSE(reply.device->restricted);
  EXPECT_TRUE(reply.device->supports_volume);
  EXPECT_EQ(reply.volume_percent, 59);
}

TEST_F(PlayerEndpointTest, PausedTrack) {
  const core::PlayerReply& reply = parse_fixture("player_paused.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  EXPECT_FALSE(reply.is_playing);
  EXPECT_EQ(reply.progress_ms, 64000U);
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->title.view(), "Placeholder Paused Track");
  EXPECT_EQ(reply.track->artist.view(), "Placeholder Artist Three");
  EXPECT_EQ(reply.track->duration_ms, 278000U);
  EXPECT_EQ(reply.volume_percent, 35);
}

TEST_F(PlayerEndpointTest, NothingLoadedHasADeviceButNoTrack) {
  const core::PlayerReply& reply = parse_fixture("player_nothing_loaded.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  EXPECT_FALSE(reply.is_playing);
  EXPECT_FALSE(reply.track);
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->name.view(), "Placeholder Speaker");
  EXPECT_EQ(reply.volume_percent, 59);
}

TEST_F(PlayerEndpointTest, EpisodeIsNotATrack) {
  const core::PlayerReply& reply = parse_fixture("player_episode.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  EXPECT_TRUE(reply.is_playing);
  EXPECT_FALSE(reply.track);
  ASSERT_TRUE(reply.device);
  EXPECT_TRUE(reply.device->active);

  // So is an item Spotify leaves null while something plays.
  const core::PlayerReply& unknown = parse(200, R"({"is_playing":true,"item":null})");
  ASSERT_EQ(unknown.kind, Kind::kPlayback);
  EXPECT_FALSE(unknown.track);
  EXPECT_FALSE(unknown.device);
}

TEST_F(PlayerEndpointTest, NullDeviceIdAndVolume) {
  const core::PlayerReply& reply = parse_fixture("player_null_volume_and_id.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->id.view(), "");
  EXPECT_TRUE(reply.device->active);
  EXPECT_EQ(reply.device->name.view(), "Placeholder Speaker");
  EXPECT_FALSE(reply.volume_percent);
  EXPECT_TRUE(reply.track);
}

TEST_F(PlayerEndpointTest, NoImagesMeansNoCover) {
  const core::PlayerReply& reply = parse_fixture("player_no_images.json");
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->title.view(), "Placeholder Track Without Art");
  EXPECT_EQ(reply.track->cover_url.view(), "");
}

TEST_F(PlayerEndpointTest, EscapedStringsAreDecoded) {
  const core::PlayerReply& reply = parse_fixture("player_escapes.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->title.view(), "Caf\xC3\xA9 \"Quoted\" \\ Back/slash \xF0\x9F\x8E\xB5");
  EXPECT_EQ(reply.track->artist.view(),
            "Bj\xC3\xB6rk Placeholder, Line Break \"Artist\" \\ Two, Lone \xEF\xBF\xBD Surrogate");
  EXPECT_EQ(reply.track->cover_url.view(), "https://i.scdn.co/image/placeholder-escaped-640");
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->name.view(), "Kitchen \xE2\x80\x9CSpeaker\xE2\x80\x9D ");
  EXPECT_EQ(reply.device->type.view(), "Smart Speaker");
  EXPECT_EQ(reply.volume_percent, 20);
}

TEST_F(PlayerEndpointTest, LongStringsAreCutAndLongIdsAndUrlsDropped) {
  const core::PlayerReply& reply = parse_fixture("player_long_strings.json");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  ASSERT_TRUE(reply.track);
  // 255 bytes, then a 2-byte character that would end past 256.
  EXPECT_EQ(reply.track->title.view(), std::string(255, 'T'));
  EXPECT_EQ(reply.track->artist.view(),
            std::string(100, 'A') + ", " + std::string(100, 'B') + ", " + std::string(52, 'C'));
  EXPECT_EQ(reply.track->cover_url.view(), "");
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->id.view(), "");
  EXPECT_TRUE(reply.device->active);
  EXPECT_EQ(reply.device->name.view(), std::string(64, 'N'));
  EXPECT_EQ(reply.device->type.view(), std::string(32, 'Y'));
  EXPECT_EQ(reply.volume_percent, 100);
}

TEST_F(PlayerEndpointTest, CoverIsTheSmallestImageAtLeast300PxWideElseTheFirst) {
  const std::string a = image(640, "https://i.scdn.co/image/a");
  const std::string b = image(300, "https://i.scdn.co/image/b");
  const std::string c = image(64, "https://i.scdn.co/image/c");
  const std::string d = image(320, "https://i.scdn.co/image/d");
  EXPECT_EQ(cover_for("[" + a + "," + b + "," + c + "]"), "https://i.scdn.co/image/b");
  EXPECT_EQ(cover_for("[" + c + "," + a + "," + d + "]"), "https://i.scdn.co/image/d");
  EXPECT_EQ(cover_for("[" + c + "," + image(200, "https://i.scdn.co/image/e") + "]"),
            "https://i.scdn.co/image/c");
  EXPECT_EQ(cover_for(R"([{"url":"https://i.scdn.co/image/f","width":null}])"),
            "https://i.scdn.co/image/f");
  EXPECT_EQ(cover_for("[]"), "");
  EXPECT_EQ(cover_for("null"), "");
}

TEST_F(PlayerEndpointTest, CoverMustBeHttps) {
  EXPECT_EQ(cover_for("[" + image(640, "http://i.scdn.co/image/a") + "]"), "");
  EXPECT_EQ(cover_for("[" + image(640, "javascript:alert(1)") + "]"), "");
  EXPECT_EQ(cover_for(R"([{"url":null,"width":640}])"), "");
  EXPECT_EQ(cover_for(R"([{"width":640}])"), "");
}

TEST_F(PlayerEndpointTest, OddNumbersBecomeZeroOrNone) {
  for (const std::string_view progress : {"null", "-5", "1.5", "\"7\""}) {
    const std::string body = R"({"is_playing":true,"progress_ms":)" + std::string(progress) + "}";
    EXPECT_EQ(parse(200, body).progress_ms, 0U) << progress;
  }
  for (const std::string_view percent : {"null", "-1", "101", "50.5", "\"50\"", "true"}) {
    const std::string body = R"({"is_playing":true,"device":{"name":"D","volume_percent":)" +
                             std::string(percent) + "}}";
    const core::PlayerReply& reply = parse(200, body);
    EXPECT_TRUE(reply.device) << percent;
    EXPECT_FALSE(reply.volume_percent) << percent;
  }
  for (const int percent : {0, 100}) {
    const std::string body =
        R"({"is_playing":true,"device":{"volume_percent":)" + std::to_string(percent) + "}}";
    EXPECT_EQ(parse(200, body).volume_percent, percent);
  }
}

TEST_F(PlayerEndpointTest, MissingFieldsHaveDefaults) {
  const core::PlayerReply& reply =
      parse(200, R"({"is_playing":false,"item":{"type":"track"},"device":{}})");
  ASSERT_EQ(reply.kind, Kind::kPlayback);
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->title.view(), "");
  EXPECT_EQ(reply.track->artist.view(), "");
  EXPECT_EQ(reply.track->cover_url.view(), "");
  EXPECT_EQ(reply.track->duration_ms, 0U);
  ASSERT_TRUE(reply.device);
  EXPECT_EQ(reply.device->id.view(), "");
  EXPECT_FALSE(reply.device->active);
  EXPECT_FALSE(reply.device->restricted);
  EXPECT_FALSE(reply.device->supports_volume);
  EXPECT_FALSE(reply.volume_percent);

  // An item without a type, or a device that is not an object, is ignored.
  const core::PlayerReply& other =
      parse(200, R"({"is_playing":true,"item":{"name":"x"},"device":[]})");
  EXPECT_FALSE(other.track);
  EXPECT_FALSE(other.device);
}

TEST_F(PlayerEndpointTest, ArtistsWithoutNamesAreSkipped) {
  const core::PlayerReply& reply = parse(
      200, R"({"is_playing":true,"item":{"type":"track","artists":[{"name":"One"},{"name":null},)"
           R"({},{"name":""},{"name":"bad \q"},{"name":"Two"}]}})");
  ASSERT_TRUE(reply.track);
  EXPECT_EQ(reply.track->artist.view(), "One, Two");
}

TEST_F(PlayerEndpointTest, NoContentAndEmptyBodiesAreNoPlayback) {
  EXPECT_EQ(parse(204, "").kind, Kind::kNoPlayback);
  EXPECT_EQ(parse(200, "").kind, Kind::kNoPlayback);
}

TEST_F(PlayerEndpointTest, AnyRateLimitIsRateLimitedWithItsRetryAfterWhenNumeric) {
  const core::PlayerReply& reply = parse(429, "", "Retry-After: 30\r\n");
  EXPECT_EQ(reply.kind, Kind::kRateLimited);
  EXPECT_EQ(reply.retry_after_s, 30U);
  EXPECT_EQ(parse(429, "", "Retry-After: 999999999\r\n").retry_after_s, 999999999U);
  for (const std::string_view headers :
       {"", "Retry-After: 1234567890\r\n", "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n"}) {
    const core::PlayerReply& without = parse(429, "", headers);
    EXPECT_EQ(without.kind, Kind::kRateLimited) << headers;
    EXPECT_EQ(without.retry_after_s, std::nullopt) << headers;
  }
  EXPECT_EQ(parse(429, fixture("player_playing.json")).kind, Kind::kRateLimited)
      << "its body is never read";
  EXPECT_FALSE(reply_.track);
}

TEST_F(PlayerEndpointTest, UnusableBodiesFail) {
  for (const std::string_view body :
       {"<html>busy</html>", "[]", "\"text\"", "null", "{}", R"({"is_playing":"yes"})",
        R"({"is_playing":null})", R"({"is_playing":1})", R"({"is_playing":true)", " "}) {
    EXPECT_EQ(parse(200, body).kind, Kind::kFailed) << body;
  }
}

TEST_F(PlayerEndpointTest, OtherStatusesFail) {
  for (const int status : {202, 401, 403, 404, 500, 502, 503}) {
    EXPECT_EQ(parse(status, fixture("player_playing.json")).kind, Kind::kFailed) << status;
  }
}

TEST_F(PlayerEndpointTest, EachParseResetsTheReplyInPlace) {
  ASSERT_TRUE(parse_fixture("player_playing.json").track);
  const core::PlayerReply& reply = parse(204, "");
  EXPECT_EQ(reply.kind, Kind::kNoPlayback);
  EXPECT_FALSE(reply.is_playing);
  EXPECT_EQ(reply.progress_ms, 0U);
  EXPECT_FALSE(reply.track);
  EXPECT_FALSE(reply.device);
  EXPECT_FALSE(reply.volume_percent);

  ASSERT_EQ(parse(429, "", "Retry-After: 5\r\n").retry_after_s, 5U);
  EXPECT_EQ(parse(503, "").retry_after_s, std::nullopt);
}

// --- Player commands ------------------------------------------------------

TEST(PlayerCommandTest, TransportKindsAreSpotifysPlayerCommandsWithoutAQuery) {
  struct Expected {
    core::CommandKind kind;
    std::string_view method;
    std::string_view target;
  };
  using core::CommandKind;
  const Expected requests[] = {{CommandKind::kPlay, "PUT", "/v1/me/player/play"},
                               {CommandKind::kPause, "PUT", "/v1/me/player/pause"},
                               {CommandKind::kNext, "POST", "/v1/me/player/next"},
                               {CommandKind::kPrev, "POST", "/v1/me/player/previous"}};
  for (const Expected& expected : requests) {
    SCOPED_TRACE(core::to_string(expected.kind));
    const std::optional<TransportRequest> request = transport_request(expected.kind);
    ASSERT_TRUE(request);
    EXPECT_EQ(request->method, expected.method);
    EXPECT_EQ(request->target, expected.target);
    EXPECT_EQ(request->target.find('?'), std::string_view::npos) << "no query, so no device_id";
  }
}

TEST(PlayerCommandTest, TransportRequestsCoverOnlyTheTransportKinds) {
  for (std::size_t i = 0; i < core::kCommandKindCount; ++i) {
    const auto kind = static_cast<core::CommandKind>(i);
    EXPECT_EQ(transport_request(kind).has_value(),
              core::class_of(kind) == core::CommandClass::kTransport)
        << core::to_string(kind);
  }
  EXPECT_FALSE(transport_request(core::CommandKind::kVolume));
  EXPECT_FALSE(transport_request(core::CommandKind::kDevice));
}

TEST(PlayerCommandTest, A2xxAcceptsTheCommandAndAnythingElseFailsIt) {
  for (const int status : {200, 201, 202, 204, 299}) {
    EXPECT_EQ(command_reply_error(status), std::nullopt) << status;
  }
  EXPECT_EQ(command_reply_error(404), core::ApiError::kNoActiveDevice);
  EXPECT_EQ(command_reply_error(429), core::ApiError::kRateLimited);
  for (const int status : {0, 100, 199, 300, 304, 400, 401, 403, 405, 409, 411, 500, 502, 503}) {
    EXPECT_EQ(command_reply_error(status), core::ApiError::kUpstreamRejected) << status;
  }
}

// --- Device poll ------------------------------------------------------------

using DevicesKind = core::DevicesReply::Kind;

class DevicesEndpointTest : public ::testing::Test {
 protected:
  const core::DevicesReply& parse(int status, std::string_view body,
                                  std::string_view headers = {}) {
    const tests::HttpResponse response(status, body, headers);
    EXPECT_TRUE(response.parsed());
    parse_devices_reply(response.message(), reply_);
    return reply_;
  }

  // The IDs of the parsed devices, in order.
  std::vector<std::string> ids() const {
    std::vector<std::string> result;
    for (std::size_t i = 0; i < reply_.count; ++i) {
      result.emplace_back(reply_.devices[i].id.view());
    }
    return result;
  }

  core::DevicesReply reply_;
};

TEST_F(DevicesEndpointTest, TargetIsSpotifysDeviceList) {
  EXPECT_EQ(kDevicesTarget, "/v1/me/player/devices");
}

TEST_F(DevicesEndpointTest, ListKeepsEachUsableDeviceInOrderWithNoneActive) {
  const core::DevicesReply& reply = parse(200, fixture("devices_list.json"));
  ASSERT_EQ(reply.kind, DevicesKind::kDevices);
  ASSERT_EQ(reply.count, 4U) << "the null ID, the 65-byte ID and the string are skipped";
  EXPECT_EQ(ids(), (std::vector<std::string>{"0000000000000000000000000000000000000001",
                                             "0000000000000000000000000000000000000002",
                                             "0000000000000000000000000000000000000003",
                                             "0000000000000000000000000000000000000004"}));
  const core::PlaybackModel::Device& computer = reply.devices[0];
  EXPECT_EQ(computer.name.view(), "Placeholder Computer");
  EXPECT_EQ(computer.type.view(), "Computer");
  EXPECT_FALSE(computer.active) << "only the playback poll says which device is active";
  EXPECT_FALSE(computer.restricted);
  EXPECT_TRUE(computer.supports_volume);
  EXPECT_EQ(reply.devices[1].type.view(), "Smartphone");
  EXPECT_FALSE(reply.devices[1].supports_volume);
  EXPECT_EQ(reply.devices[2].name.view(), "Placeholder Kitchen Speaker");
  EXPECT_TRUE(reply.devices[2].restricted);
  EXPECT_EQ(reply.devices[3].name.view(), "Caf\xC3\xA9 \"Cast\" \\ Living Room");
  EXPECT_EQ(reply.devices[3].type.view(), "CastAudio");
  for (std::size_t i = 0; i < reply.count; ++i) {
    EXPECT_FALSE(reply.devices[i].active) << i;
  }
}

TEST_F(DevicesEndpointTest, OnlyTheFirstSixteenUsableDevicesAreKept) {
  const core::DevicesReply& reply = parse(200, fixture("devices_many.json"));
  ASSERT_EQ(reply.kind, DevicesKind::kDevices);
  ASSERT_EQ(reply.count, core::PlaybackModel::kMaxDevices);
  EXPECT_EQ(reply.devices[0].id.view(), "0000000000000000000000000000000000000101");
  EXPECT_EQ(reply.devices[0].name.view(), "Placeholder Device 01");
  EXPECT_EQ(reply.devices[15].id.view(), "0000000000000000000000000000000000000116");
  EXPECT_EQ(reply.devices[15].name.view(), "Placeholder Device 16");
}

TEST_F(DevicesEndpointTest, EmptyListIsUsable) {
  const core::DevicesReply& reply = parse(200, fixture("devices_empty.json"));
  EXPECT_EQ(reply.kind, DevicesKind::kDevices);
  EXPECT_EQ(reply.count, 0U);
}

TEST_F(DevicesEndpointTest, UnusableEntriesAreSkipped) {
  const std::string id64(64, 'i');
  const std::string escaped64 = [] {
    std::string text;
    for (int i = 0; i < 64; ++i) {
      text += "\\u0041";  // One decoded byte each.
    }
    return text;
  }();
  const std::string body =
      R"({"devices":[{"id":""},{"id":5},{"id":true},{"id":["x"]},{"name":"no id"},null,[],7,)"
      R"({"id":"bad \q escape"},{"id":")" + std::string(65, 'x') + R"("},{"id":")" + id64 +
      R"(","is_restricted":"yes","supports_volume":1},{"id":")" + escaped64 + R"("}]})";
  const core::DevicesReply& reply = parse(200, body);
  ASSERT_EQ(reply.kind, DevicesKind::kDevices);
  EXPECT_EQ(ids(), (std::vector<std::string>{id64, std::string(64, 'A')}));
  EXPECT_FALSE(reply.devices[0].restricted) << "only a boolean counts";
  EXPECT_FALSE(reply.devices[0].supports_volume) << "only a boolean counts";
  EXPECT_EQ(reply.devices[0].name.view(), "");
  EXPECT_EQ(reply.devices[0].type.view(), "");
}

TEST_F(DevicesEndpointTest, LongNamesAndTypesAreCut) {
  const core::DevicesReply& reply = parse(
      200, R"({"devices":[{"id":"a","name":")" + std::string(80, 'N') + R"(","type":")" +
               std::string(40, 'Y') + R"("}]})");
  ASSERT_EQ(reply.count, 1U);
  EXPECT_EQ(reply.devices[0].name.view(), std::string(64, 'N'));
  EXPECT_EQ(reply.devices[0].type.view(), std::string(32, 'Y'));
}

TEST_F(DevicesEndpointTest, AnyOther200IsUnusable) {
  for (const std::string_view body :
       {"", " ", "{}", R"({"devices":null})", R"({"devices":{}})", R"({"devices":"[]"})", "[]",
        "null", "<html>busy</html>", R"({"devices":[)"}) {
    EXPECT_EQ(parse(200, body).kind, DevicesKind::kFailed) << body;
    EXPECT_EQ(reply_.count, 0U) << body;
  }
}

TEST_F(DevicesEndpointTest, AnyRateLimitIsRateLimitedWithItsRetryAfterWhenNumeric) {
  const core::DevicesReply& reply = parse(429, "", "Retry-After: 30\r\n");
  EXPECT_EQ(reply.kind, DevicesKind::kRateLimited);
  EXPECT_EQ(reply.retry_after_s, 30U);
  for (const std::string_view headers :
       {"", "Retry-After: 1234567890\r\n", "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n"}) {
    const core::DevicesReply& without = parse(429, fixture("devices_list.json"), headers);
    EXPECT_EQ(without.kind, DevicesKind::kRateLimited) << headers;
    EXPECT_EQ(without.retry_after_s, std::nullopt) << headers;
    EXPECT_EQ(without.count, 0U) << "its body is never read";
  }
}

TEST_F(DevicesEndpointTest, OtherStatusesFail) {
  for (const int status : {201, 204, 401, 403, 404, 500, 502, 503}) {
    EXPECT_EQ(parse(status, fixture("devices_list.json")).kind, DevicesKind::kFailed) << status;
    EXPECT_EQ(reply_.count, 0U) << status;
  }
}

TEST_F(DevicesEndpointTest, EachParseResetsTheReplyInPlace) {
  ASSERT_EQ(parse(200, fixture("devices_list.json")).count, 4U);
  const core::DevicesReply& reply = parse(200, fixture("devices_empty.json"));
  EXPECT_EQ(reply.count, 0U);
  for (const core::PlaybackModel::Device& device : reply.devices) {
    EXPECT_EQ(device, core::PlaybackModel::Device{});
  }
  ASSERT_EQ(parse(429, "", "Retry-After: 5\r\n").retry_after_s, 5U);
  EXPECT_EQ(parse(503, "").retry_after_s, std::nullopt);
}

// --- Transfer ---------------------------------------------------------------

TEST(TransferTest, IsAPutOfOneDeviceThatStartsPlayback) {
  EXPECT_EQ(kTransferTarget, "/v1/me/player");
  TransferBody buffer{};
  const std::string_view body = build_transfer_body(kDeviceId, buffer);
  EXPECT_EQ(body, R"({"device_ids":["0000000000000000000000000000000000000001"],"play":true})");
  EXPECT_EQ(body.data(), buffer.data());
}

TEST(TransferTest, IdIsEscapedAsAJsonString) {
  TransferBody buffer{};
  EXPECT_EQ(build_transfer_body(R"(id"with\quote)", buffer),
            R"({"device_ids":["id\"with\\quote"],"play":true})");
  EXPECT_EQ(build_transfer_body("Caf\xC3\xA9", buffer),
            "{\"device_ids\":[\"Caf\xC3\xA9\"],\"play\":true}");
}

TEST(TransferTest, LongestIdFitsEvenWhenEveryByteIsEscaped) {
  TransferBody buffer{};
  const std::string id(core::PlaybackModel::kDeviceIdCapacity, '"');
  std::string escaped;
  for (std::size_t i = 0; i < id.size(); ++i) {
    escaped += "\\\"";
  }
  EXPECT_EQ(build_transfer_body(id, buffer),
            R"({"device_ids":[")" + escaped + R"("],"play":true})");
}

TEST(TransferTest, NoBodyForAnEmptyIdOneTooLongOrAControlCharacter) {
  TransferBody buffer{};
  ASSERT_FALSE(build_transfer_body(kDeviceId, buffer).empty());
  EXPECT_TRUE(build_transfer_body("", buffer).empty());
  EXPECT_TRUE(build_transfer_body(std::string(100, '"'), buffer).empty());
  EXPECT_TRUE(build_transfer_body(std::string_view("a\0b", 3), buffer).empty());
  EXPECT_TRUE(build_transfer_body("a\x01" "b", buffer).empty());
  EXPECT_TRUE(std::all_of(buffer.begin(), buffer.end(), [](char c) { return c == '\0'; }));
}

// --- Volume -------------------------------------------------------------------

TEST(VolumeTargetTest, IsTheVolumePathWithTheLevelAndNoDeviceId) {
  VolumeTarget buffer{};
  // Longest first: a shorter target keeps none of a longer one's tail.
  for (const int percent : {100, 59, 7, 0}) {
    SCOPED_TRACE(percent);
    const std::string_view target = build_volume_target(static_cast<std::uint8_t>(percent), buffer);
    EXPECT_EQ(target, "/v1/me/player/volume?volume_percent=" + std::to_string(percent));
    EXPECT_EQ(target.data(), buffer.data());
    EXPECT_EQ(target.find("device_id"), std::string_view::npos);
    EXPECT_TRUE(std::all_of(buffer.begin() + static_cast<std::ptrdiff_t>(target.size()),
                            buffer.end(), [](char c) { return c == '\0'; }));
  }
}

TEST(VolumeTargetTest, NoTargetAboveOneHundred) {
  VolumeTarget buffer{};
  for (const int percent : {101, 200, 255}) {
    ASSERT_FALSE(build_volume_target(100, buffer).empty());
    EXPECT_TRUE(build_volume_target(static_cast<std::uint8_t>(percent), buffer).empty()) << percent;
    EXPECT_TRUE(std::all_of(buffer.begin(), buffer.end(), [](char c) { return c == '\0'; }));
  }
}

}  // namespace
}  // namespace picoloco::adapters::spotify
