// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-plugin-host の間の制御メッセージのスキーマの単体テスト。すべての種類が往復で
// 値を保つことと、壊れた行、版の違い、欠けたフィールド、範囲外の値を拒否することを検証する。

#include "vocroz/plugin_host/host_messages.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace vocroz::plugin_host {
namespace {

session::PluginDescription sample_plugin() {
    session::PluginDescription plugin;
    plugin.name = "ルームリバーブ";
    plugin.vendor = "Example Audio";
    plugin.version = "1.2.3";
    plugin.file_path = "C:/Program Files/Common Files/VST3/Room Reverb.vst3";
    plugin.identifier = "VST3-Room Reverb-1a2b3c4d";
    plugin.input_channels = 2;
    plugin.output_channels = 2;
    return plugin;
}

void expect_request_round_trip(const HostRequest& request) {
    const std::string line = serialize_host_request(request);
    EXPECT_EQ(line.find('\n'), std::string::npos);
    auto parsed = parse_host_request(line);
    ASSERT_TRUE(parsed.has_value()) << line;
    EXPECT_EQ(parsed.value(), request);
}

void expect_reply_round_trip(const HostReply& reply) {
    const std::string line = serialize_host_reply(reply);
    EXPECT_EQ(line.find('\n'), std::string::npos);
    auto parsed = parse_host_reply(line);
    ASSERT_TRUE(parsed.has_value()) << line;
    EXPECT_EQ(parsed.value(), reply);
}

HostMessageError reply_error(const std::string& line) {
    auto result = parse_host_reply(line);
    EXPECT_FALSE(result.has_value()) << line;
    return result.has_value() ? HostMessageError::kMalformedJson : result.error();
}

HostMessageError request_error(const std::string& line) {
    auto result = parse_host_request(line);
    EXPECT_FALSE(result.has_value()) << line;
    return result.has_value() ? HostMessageError::kMalformedJson : result.error();
}

TEST(HostMessagesTest, RoundTripsEveryRequest) {
    expect_request_round_trip({1, HostLoadRequest{sample_plugin(), "plg-ab-m", "plg-ab-s"}});
    expect_request_round_trip({2, HostSaveStateRequest{}});
    expect_request_round_trip({3, HostRestoreStateRequest{{0x00, 0x7F, 0x80, 0xFF}}});
    expect_request_round_trip({4, HostRestoreStateRequest{}});
    expect_request_round_trip({5, HostOpenEditorRequest{"挿入 1: ルームリバーブ"}});
    expect_request_round_trip({6, HostCloseEditorRequest{}});
}

TEST(HostMessagesTest, RoundTripsEveryReply) {
    expect_reply_round_trip({1, HostLoadedReply{{0, 2}, 4096}});
    expect_reply_round_trip({2, HostLoadFailedReply{session::PluginLoadError::kNotFound}});
    expect_reply_round_trip({3, HostLoadFailedReply{session::PluginLoadError::kUnsupportedLayout}});
    expect_reply_round_trip({4, HostLoadFailedReply{session::PluginLoadError::kInstantiateFailed}});
    expect_reply_round_trip({5, HostStateReply{{1, 2, 3}}});
    expect_reply_round_trip({6, HostDoneReply{}});
    expect_reply_round_trip({7, HostFailedReply{}});
    expect_reply_round_trip({0, HostEditorClosedNotice{}});
}

TEST(HostMessagesTest, RejectsMalformedAndOtherVersions) {
    EXPECT_EQ(reply_error("plugin says hello"), HostMessageError::kMalformedJson);
    EXPECT_EQ(reply_error("[1,2]"), HostMessageError::kMalformedJson);
    EXPECT_EQ(reply_error(R"({"version":2,"id":1,"type":"done"})"),
              HostMessageError::kUnsupportedVersion);
    EXPECT_EQ(reply_error(R"({"id":1,"type":"done"})"), HostMessageError::kMissingField);
    EXPECT_EQ(request_error(R"({"version":1,"type":"save_state"})"),
              HostMessageError::kMissingField);
}

TEST(HostMessagesTest, RejectsUnknownTypesAndRepliesWithoutId) {
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"explode"})"),
              HostMessageError::kInvalidValue);
    // 番号 0 は知らせだけに使う。依頼と、知らせ以外の返事には番号が要る。
    EXPECT_EQ(reply_error(R"({"version":1,"id":0,"type":"done"})"),
              HostMessageError::kInvalidValue);
    EXPECT_EQ(request_error(R"({"version":1,"id":0,"type":"save_state"})"),
              HostMessageError::kInvalidValue);
    // 依頼の種類を返事として送られても受け付けない（逆も同じ）。
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"save_state"})"),
              HostMessageError::kInvalidValue);
    EXPECT_EQ(request_error(R"({"version":1,"id":1,"type":"done"})"),
              HostMessageError::kInvalidValue);
}

TEST(HostMessagesTest, RejectsLoadedLayoutsTheGraphCannotUse) {
    // 出力のないプラグインと、3 チャンネル以上は、グラフのノードにできない。
    EXPECT_EQ(
        reply_error(
            R"({"version":1,"id":1,"type":"loaded","inputs":2,"outputs":0,"latency_samples":0})"),
        HostMessageError::kInvalidValue);
    EXPECT_EQ(
        reply_error(
            R"({"version":1,"id":1,"type":"loaded","inputs":3,"outputs":2,"latency_samples":0})"),
        HostMessageError::kInvalidValue);
    EXPECT_EQ(
        reply_error(
            R"({"version":1,"id":1,"type":"loaded","inputs":2,"outputs":2,"latency_samples":-1})"),
        HostMessageError::kMissingField);
    EXPECT_EQ(
        reply_error(
            R"({"version":1,"id":1,"type":"loaded","inputs":2,"outputs":2,"latency_samples":4294967296})"),
        HostMessageError::kInvalidValue);
}

TEST(HostMessagesTest, RejectsBrokenState) {
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"state","state":"abc"})"),
              HostMessageError::kInvalidValue);
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"state","state":"zz"})"),
              HostMessageError::kInvalidValue);
    // 大文字は書かないので受け付けない（形を 1 つに決める）。
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"state","state":"AB"})"),
              HostMessageError::kInvalidValue);
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"state"})"),
              HostMessageError::kMissingField);
}

TEST(HostMessagesTest, RejectsSharedObjectNamesThatEscapeTheNamespace) {
    HostLoadRequest request{sample_plugin(), "plg-ab-m", "plg-ab-s"};
    for (const std::string& bad :
         std::vector<std::string>{"../etc", "Global\\x", "", std::string(65, 'a')}) {
        request.memory_name = bad;
        EXPECT_FALSE(parse_host_request(serialize_host_request({1, request})).has_value()) << bad;
    }
}

TEST(HostMessagesTest, RejectsLoadWithoutPluginIdentifier) {
    session::PluginDescription plugin = sample_plugin();
    plugin.identifier.clear();
    EXPECT_EQ(request_error(serialize_host_request({1, HostLoadRequest{plugin, "a", "b"}})),
              HostMessageError::kInvalidValue);
}

TEST(HostMessagesTest, RejectsUnknownLoadError) {
    EXPECT_EQ(reply_error(R"({"version":1,"id":1,"type":"load_failed","error":"boom"})"),
              HostMessageError::kInvalidValue);
}

}  // namespace
}  // namespace vocroz::plugin_host
