// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の起動オプションのパースの単体テスト。

#include "launch_options.h"

#include <vector>

#include <gtest/gtest.h>

namespace vocroz::pa_video {
namespace {

std::variant<LaunchOptions, LaunchError> parse(std::vector<const char*> args) {
    return parse_launch_options(common::Args{args.data(), args.size()});
}

TEST(LaunchOptionsTest, ParsesTheArgumentsPaEngineGives) {
    const auto parsed =
        parse({"--data-dir=C:\\Users\\a\\VOCROZ", "--log-level=debug", "--audio-feed=1234"});
    ASSERT_TRUE(std::holds_alternative<LaunchOptions>(parsed));
    const auto& options = std::get<LaunchOptions>(parsed);
    EXPECT_EQ(options.command, Command::kRun);
    EXPECT_EQ(options.data_dir, "C:\\Users\\a\\VOCROZ");
    EXPECT_EQ(options.log_level, common::LogLevel::kDebug);
    EXPECT_EQ(options.audio_feed_handle, 1234U);
}

TEST(LaunchOptionsTest, VersionNeedsNothingElse) {
    const auto parsed = parse({"--version"});
    ASSERT_TRUE(std::holds_alternative<LaunchOptions>(parsed));
    EXPECT_EQ(std::get<LaunchOptions>(parsed).command, Command::kVersion);
}

TEST(LaunchOptionsTest, RunNeedsDataDirAndAudioFeed) {
    EXPECT_TRUE(std::holds_alternative<LaunchError>(parse({})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(parse({"--data-dir=C:\\d"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(parse({"--audio-feed=8"})));
}

TEST(LaunchOptionsTest, RejectsInvalidHandles) {
    for (const char* feed :
         {"--audio-feed=0", "--audio-feed=-1", "--audio-feed=12x",
          "--audio-feed=", "--audio-feed=0x10", "--audio-feed=99999999999999999999999"}) {
        EXPECT_TRUE(std::holds_alternative<LaunchError>(parse({"--data-dir=C:\\d", feed}))) << feed;
    }
}

TEST(LaunchOptionsTest, RejectsUnknownAndDuplicatedArguments) {
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse({"--data-dir=C:\\d", "--audio-feed=8", "--pipe=x"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse({"--data-dir=C:\\d", "--data-dir=C:\\e", "--audio-feed=8"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse({"--data-dir=C:\\d", "--audio-feed=8", "--audio-feed=9"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse({"--data-dir=C:\\d", "--audio-feed=8", "--log-level=trace"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse({"--data-dir=C:\\d", "--audio-feed=8", "--log-level=info", "--log-level=info"})));
}

}  // namespace
}  // namespace vocroz::pa_video
