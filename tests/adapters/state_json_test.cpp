// The AD-5 v1 snapshot printer, fed by a real Poller so the model holds what
// the poller stores.

#include "adapters/http/state_json.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "adapters/spotify/json_text.hpp"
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

class StateJsonTest : public ::testing::Test {
 protected:
  std::string print(std::uint64_t now_ms) {
    std::string text;
    const StateJson state{model_, now_ms};
    const std::size_t printed = mg_xprintf(append_char, &text, "%M", print_state_json, &state);
    EXPECT_EQ(printed, text.size());
    int length = 0;
    EXPECT_EQ(mg_json_get(mg_str_n(text.data(), text.size()), "$", &length), 0) << text;
    EXPECT_EQ(static_cast<std::size_t>(length), text.size()) << text;
    return text;
  }

  // The decoded value of the string at `path` in `json`.
  static std::string text_at(const std::string& json, const char* path) {
    core::FixedString<512> text;
    EXPECT_TRUE(spotify::decode_json_text(spotify::json_token(std::string_view(json), path), text))
        << path << " in " << json;
    return std::string(text.view());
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
  core::PlayerReply reply_;
};

TEST_F(StateJsonTest, StartingSnapshotHasNoPlaybackAndNoAge) {
  EXPECT_EQ(print(123456), kStarting);
}

TEST_F(StateJsonTest, UnprovisionedSnapshot) {
  core::PlaybackModel model;
  const core::Poller poller(model, core::Status::kUnprovisioned);
  std::string text;
  const StateJson state{model, 0};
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
  reply_.device->active = false;
  reply_.volume_percent.reset();
  finish(1000);
  const std::string text = print(1000);
  EXPECT_EQ(spotify::json_token(std::string_view(text), "$.active_device_id"), "null");
  EXPECT_EQ(spotify::json_token(std::string_view(text), "$.volume"),
            R"({"supported":true,"percent":null})");
  EXPECT_EQ(spotify::json_token(std::string_view(text), "$.devices[0].active"), "false");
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

}  // namespace
}  // namespace picoloco::adapters::http
