// The AD-5 v1 snapshot and error printers, fed by a real Poller and
// CommandQueue so the snapshot holds what they store.

#include "adapters/http/state_json.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

#include "adapters/http/api_error.hpp"
#include "adapters/spotify/json_text.hpp"
#include "core/command.hpp"
#include "core/command_queue.hpp"
#include "core/fixed_string.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/poller.hpp"
#include "core/status.hpp"
#include "mongoose.h"

namespace picoloco::adapters::http {
namespace {

using Kind = core::PlayerReply::Kind;

constexpr std::string_view kStarting =
    R"({"v":1,"status":"starting","seq":0,"age_ms":0,"retry_after_s":0,"track":null,)"
    R"("progress_ms":0,"active_device_id":null,)"
    R"("volume":{"supported":false,"percent":null},)"
    R"("devices":[],"commands":{"transport":null,"volume":null,"device":null}})";

void append_char(char c, void* text) { static_cast<std::string*>(text)->push_back(c); }

// Checks that `text` is one JSON value, all of it.
void expect_json(const std::string& text) {
  int length = 0;
  EXPECT_EQ(mg_json_get(mg_str_n(text.data(), text.size()), "$", &length), 0) << text;
  EXPECT_EQ(static_cast<std::size_t>(length), text.size()) << text;
}

std::string print_error(core::ApiError error, std::uint32_t retry_after_s) {
  std::string text;
  const ErrorJson reply{error, retry_after_s};
  const std::size_t printed = mg_xprintf(append_char, &text, "%M", print_error_json, &reply);
  EXPECT_EQ(printed, text.size());
  expect_json(text);
  return text;
}

std::string token_at(const std::string& json, const char* path) {
  return std::string(spotify::json_token(std::string_view(json), path));
}

// The decoded value of the string at `path` in `json`.
std::string text_at(const std::string& json, const char* path) {
  core::FixedString<512> text;
  EXPECT_TRUE(spotify::decode_json_text(spotify::json_token(std::string_view(json), path), text))
      << path << " in " << json;
  return std::string(text.view());
}

class StateJsonTest : public ::testing::Test {
 protected:
  std::string print(std::uint64_t now_ms) { return print(now_ms, commands_); }

  std::string print(std::uint64_t now_ms, const core::CommandQueue& commands) {
    std::string text;
    const StateJson state{model_, commands, now_ms};
    const std::size_t printed = mg_xprintf(append_char, &text, "%M", print_state_json, &state);
    EXPECT_EQ(printed, text.size());
    expect_json(text);
    return text;
  }

  void finish(std::uint64_t now_ms) {
    poller_.state_read(now_ms);
    ASSERT_TRUE(poller_.poll_due(now_ms));
    poller_.poll_sent(now_ms);
    poller_.poll_finished(reply_, now_ms, 0);
  }

  void playing() {
    reply_.clear();
    reply_.kind = Kind::kPlayback;
    reply_.is_playing = true;
    reply_.progress_ms = 168000;
    core::PlaybackModel::Track& track = reply_.track.emplace();
    ASSERT_TRUE(track.title.assign("Placeholder Track"));
    ASSERT_TRUE(track.artist.assign("Artist One, Artist Two"));
    ASSERT_TRUE(track.cover_url.assign("https://i.scdn.co/image/placeholder-300"));
    track.duration_ms = 713000;
    core::PlaybackModel::Device& device = reply_.device.emplace();
    ASSERT_TRUE(device.id.assign("device-id-1"));
    ASSERT_TRUE(device.name.assign("Placeholder Speaker"));
    ASSERT_TRUE(device.type.assign("Speaker"));
    device.active = true;
    device.supports_volume = true;
    reply_.volume_percent = 59;
  }

  core::PlaybackModel model_;
  core::Poller poller_{model_, core::Status::kStarting};
  core::CommandQueue commands_;
  core::PlayerReply reply_;
};

TEST_F(StateJsonTest, StartingSnapshotHasNoPlaybackAndNoAge) {
  EXPECT_EQ(print(123456), kStarting);
}

TEST_F(StateJsonTest, UnprovisionedSnapshot) {
  core::PlaybackModel model;
  const core::Poller poller(model, core::Status::kUnprovisioned);
  const core::CommandQueue commands;
  std::string text;
  const StateJson state{model, commands, 0};
  mg_xprintf(append_char, &text, "%M", print_state_json, &state);
  EXPECT_NE(text.find(R"("status":"unprovisioned","seq":0)"), std::string::npos) << text;
}

TEST_F(StateJsonTest, PlayingSnapshot) {
  playing();
  finish(1000);
  EXPECT_EQ(print(1750),
            R"({"v":1,"status":"playing","seq":1,"age_ms":750,"retry_after_s":0,)"
            R"("track":{"title":"Placeholder Track","artist":"Artist One, Artist Two",)"
            R"("cover_url":"https://i.scdn.co/image/placeholder-300","duration_ms":713000},)"
            R"("progress_ms":168000,"active_device_id":"device-id-1",)"
            R"("volume":{"supported":true,"percent":59},)"
            R"("devices":[{"id":"device-id-1","name":"Placeholder Speaker","type":"Speaker",)"
            R"("active":true,"restricted":false,"supports_volume":true}],)"
            R"("commands":{"transport":null,"volume":null,"device":null}})");
}

TEST_F(StateJsonTest, IdleSnapshot) {
  playing();
  finish(1000);
  reply_.clear();
  reply_.kind = Kind::kNoPlayback;
  finish(3500);
  EXPECT_EQ(print(3500),
            R"({"v":1,"status":"idle","seq":2,"age_ms":0,"retry_after_s":0,"track":null,)"
            R"("progress_ms":0,"active_device_id":null,)"
            R"("volume":{"supported":false,"percent":null},)"
            R"("devices":[],"commands":{"transport":null,"volume":null,"device":null}})");
}

TEST_F(StateJsonTest, AgeCountsFromTheLastSuccess) {
  playing();
  finish(1000);
  const auto age_at = [this](std::uint64_t now_ms) {
    const std::string text = print(now_ms);
    return std::string(spotify::json_token(std::string_view(text), "$.age_ms"));
  };
  EXPECT_EQ(age_at(1000), "0");
  EXPECT_EQ(age_at(61000), "60000");
  EXPECT_EQ(age_at(999), "0");  // Never negative.
}

TEST_F(StateJsonTest, InactiveDeviceAndUnknownVolumePrintNull) {
  playing();
  reply_.volume_percent.reset();
  finish(1000);
  EXPECT_EQ(token_at(print(1000), "$.volume"), R"({"supported":true,"percent":null})");

  // Without an active device there is no track, no progress and no volume.
  reply_.device->active = false;
  finish(3500);
  const std::string text = print(3500);
  EXPECT_EQ(token_at(text, "$.status"), R"("no_active_device")");
  EXPECT_EQ(token_at(text, "$.track"), "null");
  EXPECT_EQ(token_at(text, "$.progress_ms"), "0");
  EXPECT_EQ(token_at(text, "$.active_device_id"), "null");
  EXPECT_EQ(token_at(text, "$.volume"), R"({"supported":false,"percent":null})");
  EXPECT_EQ(token_at(text, "$.devices[0].active"), "false");
}

TEST_F(StateJsonTest, RetryAfterCountsTheSharedWaitDownOnlyWhileRateLimited) {
  playing();
  finish(1000);
  poller_.rate_limited(8, 3500, 0);
  EXPECT_EQ(token_at(print(4000), "$.status"), R"("rate_limited")");
  for (const auto& [now_ms, left] : {std::pair<std::uint64_t, std::string_view>{4000, "8"},
                                     {4600, "7"},
                                     {11499, "1"},
                                     {11500, "0"}}) {
    EXPECT_EQ(token_at(print(now_ms), "$.retry_after_s"), left) << now_ms;
  }
  poller_.tick(11500);
  EXPECT_EQ(token_at(print(11500), "$.status"), R"("playing")");
  EXPECT_EQ(token_at(print(11500), "$.retry_after_s"), "0");

  // A blocked status shows 0, even with a wait pending.
  poller_.rate_limited(30, 12000, 0);
  poller_.authorization_expired();
  EXPECT_EQ(token_at(print(12000), "$.status"), R"("auth_expired")");
  EXPECT_EQ(token_at(print(12000), "$.retry_after_s"), "0");
}

TEST_F(StateJsonTest, EmptyStringsPrintAsEmptyStrings) {
  playing();
  reply_.track->title.clear();
  reply_.track->artist.clear();
  reply_.track->cover_url.clear();
  reply_.device->name.clear();
  reply_.device->type.clear();
  reply_.device->id.clear();
  finish(1000);
  const std::string text = print(1000);
  EXPECT_NE(text.find(R"("track":{"title":"","artist":"","cover_url":"","duration_ms":713000})"),
            std::string::npos)
      << text;
  EXPECT_NE(text.find(R"("devices":[{"id":"","name":"","type":"",)"), std::string::npos) << text;
  EXPECT_NE(text.find(R"("active_device_id":null)"), std::string::npos) << text;
}

TEST_F(StateJsonTest, EscapedStringsParseBackToTheModel) {
  playing();
  const std::string_view title = "Say \"hi\" \\ back/slash Caf\xC3\xA9 \xF0\x9F\x8E\xB5";
  const std::string_view artist = "Bj\xC3\xB6rk, \"Quoted\" \\ Artist";
  const std::string_view name = "Kitchen \xE2\x80\x9CSpeaker\xE2\x80\x9D";
  ASSERT_TRUE(reply_.track->title.assign(title));
  ASSERT_TRUE(reply_.track->artist.assign(artist));
  ASSERT_TRUE(reply_.device->name.assign(name));
  ASSERT_TRUE(reply_.device->id.assign("id\"with\\quotes"));
  finish(1000);
  const std::string text = print(1000);
  EXPECT_NE(text.find(R"("title":"Say \"hi\" \\ back/slash )"), std::string::npos) << text;
  EXPECT_EQ(text_at(text, "$.track.title"), title);
  EXPECT_EQ(text_at(text, "$.track.artist"), artist);
  EXPECT_EQ(text_at(text, "$.devices[0].name"), name);
  EXPECT_EQ(text_at(text, "$.devices[0].id"), "id\"with\\quotes");
  EXPECT_EQ(text_at(text, "$.active_device_id"), "id\"with\\quotes");
}

TEST_F(StateJsonTest, AuthExpiredSnapshotIsCleared) {
  playing();
  finish(1000);
  poller_.authorization_expired();
  EXPECT_EQ(print(2000),
            R"({"v":1,"status":"auth_expired","seq":2,"age_ms":1000,"retry_after_s":0,)"
            R"("track":null,)"
            R"("progress_ms":0,"active_device_id":null,)"
            R"("volume":{"supported":false,"percent":null},)"
            R"("devices":[],"commands":{"transport":null,"volume":null,"device":null}})");
}

// --- Commands ----------------------------------------------------------------

TEST_F(StateJsonTest, CommandsShowNullBeforeTheFirstCommandOfEachClass) {
  EXPECT_EQ(token_at(print(0), "$.commands"),
            R"({"transport":null,"volume":null,"device":null})");
  commands_.enqueue(core::CommandKind::kNext, 0);
  const std::string text = print(0);
  EXPECT_EQ(token_at(text, "$.commands.volume"), "null");
  EXPECT_EQ(token_at(text, "$.commands.device"), "null");
}

TEST_F(StateJsonTest, CommandsShowTheLatestOfEachClassAndItsState) {
  ASSERT_EQ(commands_.enqueue(core::CommandKind::kNext, 0).id, 1U);
  EXPECT_EQ(token_at(print(0), "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"queued","error":null})");
  commands_.sent();
  EXPECT_EQ(token_at(print(0), "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"sent","error":null})");
  commands_.finished(std::nullopt);
  EXPECT_EQ(token_at(print(0), "$.commands.transport"),
            R"({"id":1,"kind":"next","state":"done","error":null})");

  ASSERT_EQ(commands_.enqueue(core::CommandKind::kVolume, 0).id, 2U);
  ASSERT_EQ(commands_.enqueue(core::CommandKind::kDevice, 0).id, 3U);
  commands_.fail_next(core::ApiError::kUpstreamRejected);
  const std::string text = print(0);
  EXPECT_EQ(token_at(text, "$.commands"),
            R"({"transport":{"id":1,"kind":"next","state":"done","error":null},)"
            R"("volume":{"id":2,"kind":"volume","state":"failed","error":)"
            R"({"code":"UPSTREAM_REJECTED","message":"Spotify didn't accept it."}},)"
            R"("device":{"id":3,"kind":"device","state":"queued","error":null}})");
  EXPECT_EQ(text_at(text, "$.commands.volume.error.message"), "Spotify didn't accept it.");
}

TEST_F(StateJsonTest, DeviceCommandsPrintWithoutTheirTarget) {
  ASSERT_EQ(commands_.enqueue_device("device-target-b", 0).id, 1U);
  EXPECT_EQ(token_at(print(0), "$.commands.device"),
            R"({"id":1,"kind":"device","state":"queued","error":null})");
  commands_.fail_next(core::ApiError::kNoActiveDevice);
  const std::string text = print(0);
  EXPECT_EQ(token_at(text, "$.commands.device"),
            R"({"id":1,"kind":"device","state":"failed","error":)"
            R"({"code":"NO_ACTIVE_DEVICE","message":"Spotify has no active device."}})");
  EXPECT_EQ(text.find("device-target-b"), std::string::npos);
}

TEST_F(StateJsonTest, VolumeCommandsPrintWithoutTheirLevel) {
  ASSERT_EQ(commands_.enqueue_volume(37, 0).id, 1U);
  std::string text = print(0);
  EXPECT_EQ(token_at(text, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"queued","error":null})");
  EXPECT_EQ(text.find("37"), std::string::npos) << text;
  commands_.fail_next(core::ApiError::kVolumeUnsupported);
  text = print(0);
  EXPECT_EQ(token_at(text, "$.commands.volume"),
            R"({"id":1,"kind":"volume","state":"failed","error":)"
            R"({"code":"VOLUME_UNSUPPORTED","message":"Spotify can't set this device's volume."}})");
  EXPECT_EQ(text.find("37"), std::string::npos) << text;
}

TEST_F(StateJsonTest, SeqAddsTheQueueRevisionToTheModelSeq) {
  playing();
  finish(1000);
  EXPECT_EQ(token_at(print(1000), "$.seq"), "1");
  commands_.enqueue(core::CommandKind::kPause, 1000);
  EXPECT_EQ(token_at(print(1000), "$.seq"), "2");
  commands_.sent();
  EXPECT_EQ(token_at(print(1000), "$.seq"), "3");
  commands_.finished(std::nullopt);
  EXPECT_EQ(token_at(print(1000), "$.seq"), "4");
  reply_.is_playing = false;
  poller_.state_read(3500);
  poller_.poll_sent(3500);
  poller_.poll_finished(reply_, 3500, 0);
  EXPECT_EQ(token_at(print(3500), "$.seq"), "5");
}

TEST_F(StateJsonTest, AFailedCommandShowsEachCodeWithItsMessage) {
  for (std::size_t i = 0; i < core::kApiErrorCount; ++i) {
    const auto error = static_cast<core::ApiError>(i);
    SCOPED_TRACE(core::to_string(error));
    core::CommandQueue commands;
    commands.enqueue(core::CommandKind::kPlay, 0);
    commands.fail_next(error);
    const std::string text = print(0, commands);
    EXPECT_EQ(token_at(text, "$.commands.transport.state"), R"("failed")");
    EXPECT_EQ(text_at(text, "$.commands.transport.error.code"), core::to_string(error));
    EXPECT_EQ(text_at(text, "$.commands.transport.error.message"), message(error));
  }
}

// --- Errors ------------------------------------------------------------------

TEST(ErrorJsonTest, EveryCodeHasItsStatusAndEnvelope) {
  constexpr int kStatuses[core::kApiErrorCount] = {400, 404, 409, 409, 429, 503,
                                                   503, 503, 503, 503, 503};
  for (std::size_t i = 0; i < core::kApiErrorCount; ++i) {
    const auto error = static_cast<core::ApiError>(i);
    SCOPED_TRACE(core::to_string(error));
    EXPECT_EQ(http_status(error), kStatuses[i]);
    const std::string text = print_error(error, 8);
    EXPECT_EQ(token_at(text, "$.v"), "1");
    EXPECT_EQ(text_at(text, "$.error.code"), core::to_string(error));
    EXPECT_EQ(text_at(text, "$.error.message"), message(error));
    if (error != core::ApiError::kRateLimited) {
      EXPECT_EQ(token_at(text, "$.error.retry_after_s"), "") << "only RATE_LIMITED says when";
    }
  }
  EXPECT_EQ(print_error(core::ApiError::kRestrictedDevice, 0),
            R"({"v":1,"error":{"code":"RESTRICTED_DEVICE",)"
            R"("message":"Spotify won't let PicoLoco control this device."}})");
}

TEST(ErrorJsonTest, RateLimitedSaysWhenToRetry) {
  EXPECT_EQ(print_error(core::ApiError::kRateLimited, 8),
            R"({"v":1,"error":{"code":"RATE_LIMITED",)"
            R"("message":"Spotify asked PicoLoco to slow down.","retry_after_s":8}})");
}

TEST(ErrorJsonTest, OnlyRateLimitedRepliesCarryARetryAfterHeader) {
  const std::string json_headers(kJsonHeaders);
  EXPECT_EQ(json_headers,
            "Content-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n");
  ErrorHeaders buffer{};
  EXPECT_EQ(std::string(error_headers(core::ApiError::kRateLimited, 8, buffer)),
            json_headers + "Retry-After: 8\r\n");
  // The longest wait still fits, whole.
  EXPECT_EQ(std::string(error_headers(core::ApiError::kRateLimited, 4294967295U, buffer)),
            json_headers + "Retry-After: 4294967295\r\n");
  for (std::size_t i = 0; i < core::kApiErrorCount; ++i) {
    const auto error = static_cast<core::ApiError>(i);
    if (error != core::ApiError::kRateLimited) {
      EXPECT_EQ(std::string(error_headers(error, 8, buffer)), json_headers)
          << core::to_string(error);
    }
  }
}

TEST(ErrorJsonTest, MessagesArePlainAsciiWithoutQuotesOrBackslashes) {
  for (std::size_t i = 0; i < core::kApiErrorCount; ++i) {
    const auto error = static_cast<core::ApiError>(i);
    const std::string_view text = message(error);
    EXPECT_FALSE(text.empty()) << core::to_string(error);
    for (const char c : text) {
      EXPECT_TRUE(c >= ' ' && c <= '~' && c != '"' && c != '\\')
          << core::to_string(error) << ": " << text;
    }
  }
}

}  // namespace
}  // namespace picoloco::adapters::http
