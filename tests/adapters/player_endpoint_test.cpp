// The playback poll's reply parsing, against the fixtures in
// tests/fixtures/spotify/player_*.json. They follow Spotify's documented Get
// Playback State response and hold only placeholder values.

#include "adapters/spotify/player_endpoint.hpp"

#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/command.hpp"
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

TEST_F(PlayerEndpointTest, RateLimitNeedsANumericRetryAfter) {
  const core::PlayerReply& reply = parse(429, "", "Retry-After: 30\r\n");
  EXPECT_EQ(reply.kind, Kind::kRateLimited);
  EXPECT_EQ(reply.retry_after_s, 30U);
  EXPECT_EQ(parse(429, "", "Retry-After: 999999999\r\n").retry_after_s, 999999999U);
  EXPECT_EQ(parse(429, "").kind, Kind::kFailed);
  EXPECT_EQ(parse(429, "", "Retry-After: 1234567890\r\n").kind, Kind::kFailed);
  EXPECT_EQ(parse(429, "", "Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n").kind, Kind::kFailed);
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
  EXPECT_EQ(parse(503, "").retry_after_s, 0U);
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

TEST(PlayerCommandTest, VolumeAndDeviceHaveNoRequestYet) {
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

}  // namespace
}  // namespace picoloco::adapters::spotify
