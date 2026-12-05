// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の VST3 の設定ファイルのパースを検証します。

#include "bad_plugin_config.h"

#include <gtest/gtest.h>

namespace vocroz::tools {
namespace {

BadPluginConfig parse_ok(std::string_view text) {
    auto result = parse_bad_plugin_config(text);
    EXPECT_TRUE(std::holds_alternative<BadPluginConfig>(result)) << text;
    return std::holds_alternative<BadPluginConfig>(result) ? std::get<BadPluginConfig>(result)
                                                           : BadPluginConfig{};
}

BadPluginConfigError parse_error(std::string_view text) {
    auto result = parse_bad_plugin_config(text);
    EXPECT_TRUE(std::holds_alternative<BadPluginConfigError>(result)) << text;
    return std::holds_alternative<BadPluginConfigError>(result)
               ? std::get<BadPluginConfigError>(result)
               : BadPluginConfigError{};
}

// 空のファイルは異常なし、遅延 0 になる。
TEST(BadPluginConfigTest, EmptyTextIsNormal) {
    EXPECT_EQ(parse_ok(""), BadPluginConfig{});
    EXPECT_EQ(parse_ok("\n  \n# comment only\r\n"), BadPluginConfig{});
}

// すべてのキーを、空白、CRLF、行末のコメントを交えて読める。
TEST(BadPluginConfigTest, ReadsAllKeysWithSpacesAndComments) {
    const auto config = parse_ok(
        "# PDC の確認\r\n"
        "  load = crash-in-prepare  # 挿したときに落とす\r\n"
        "process=hang\r\n"
        "latency =4800");
    EXPECT_EQ(config.load, BadPluginLoadFault::kCrashInPrepare);
    EXPECT_EQ(config.process, BadPluginProcessMode::kHang);
    EXPECT_EQ(config.latency_samples, 4800);
}

// 読み込み時の異常の名前をすべて読める。
TEST(BadPluginConfigTest, ReadsEveryLoadFault) {
    EXPECT_EQ(parse_ok("load=none").load, BadPluginLoadFault::kNone);
    EXPECT_EQ(parse_ok("load=crash-on-module-load").load, BadPluginLoadFault::kCrashOnModuleLoad);
    EXPECT_EQ(parse_ok("load=crash-in-constructor").load, BadPluginLoadFault::kCrashInConstructor);
    EXPECT_EQ(parse_ok("load=hang-in-constructor").load, BadPluginLoadFault::kHangInConstructor);
    EXPECT_EQ(parse_ok("load=crash-in-prepare").load, BadPluginLoadFault::kCrashInPrepare);
    EXPECT_EQ(parse_ok("process=normal").process, BadPluginProcessMode::kNormal);
    EXPECT_EQ(parse_ok("process=crash").process, BadPluginProcessMode::kCrash);
}

// 遅延は 0 から親機が補正できる上限までを受け付ける。
TEST(BadPluginConfigTest, AcceptsLatencyWithinCompensationLimit) {
    EXPECT_EQ(parse_ok("latency=0").latency_samples, 0);
    EXPECT_EQ(parse_ok("latency=48000").latency_samples, kBadPluginMaxLatencySamples);
}

// 誤りは行番号付きで返し、黙って既定値にしない。
TEST(BadPluginConfigTest, RejectsMistakesWithLineNumber) {
    EXPECT_EQ(parse_error("\nload=crash-in-constuctor").line, 2);
    EXPECT_EQ(parse_error("process=crashy").line, 1);
    EXPECT_EQ(parse_error("latency=48001").line, 1);
    EXPECT_EQ(parse_error("latency=-1").line, 1);
    EXPECT_EQ(parse_error("latency=10ms").line, 1);
    EXPECT_EQ(parse_error("latency=").line, 1);
    EXPECT_EQ(parse_error("crash").line, 1);
    EXPECT_EQ(parse_error("mode=crash").line, 1);
    EXPECT_EQ(parse_error("latency=1\nlatency=2").line, 2);
}

}  // namespace
}  // namespace vocroz::tools
