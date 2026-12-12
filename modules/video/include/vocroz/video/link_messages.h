// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間の制御のパイプで運ぶメッセージの DTO と、死活監視の約束の値
// （docs/adr/0046-video-architecture.md）。JSON の形は src/wire/link_message_codec で 1 か所に
// 定義し、両方のプロセスで同じコードを使う（AGENTS.md 4.4）。
// シーンとソースの状態、プレビュー、統計などのメッセージは、それを使う WP で足す。
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <variant>

namespace vocroz::video {

/// メッセージの形式の版。形式を変えたら上げる。pa-engine と pa-video は同じフォルダから起動する
/// ので普通は一致するが、食い違ったら pa-engine はその pa-video を使わない。
inline constexpr std::uint32_t kLinkProtocolVersion = 1;

/// 1 メッセージの JSON の大きさの上限。パイプのフレーミング（ipc）の上限
/// （control_protocol::kMaxMessageBytes、64 KiB）と同じにする。
inline constexpr std::size_t kMaxLinkMessageBytes = 64 * 1024;

/// pa-video が heartbeat を送る間隔。
inline constexpr std::chrono::milliseconds kHeartbeatInterval{500};

/// pa-engine が heartbeat を待つ上限。過ぎたら pa-video がハングしたとみなして終わらせる。
/// 間隔の 6 倍にして、pa-video の優先度を下げているために CPU が混んで送信が遅れても、
/// 動いている pa-video を誤って終わらせないようにする。
inline constexpr std::chrono::milliseconds kHeartbeatTimeout{3000};

/// pa-video が接続して最初に送るメッセージ（hello）。
struct VideoHello {
    /// pa-video の kLinkProtocolVersion。
    std::uint32_t protocol_version = kLinkProtocolVersion;
    friend bool operator==(const VideoHello&, const VideoHello&) = default;
};

/// pa-video が動いていることの知らせ（heartbeat）。kHeartbeatInterval ごとに送る。
struct VideoHeartbeat {
    /// 接続してからの通し番号。1 から始める。
    std::uint64_t sequence = 0;
    friend bool operator==(const VideoHeartbeat&, const VideoHeartbeat&) = default;
};

/// pa-engine の終了に合わせて pa-video を終わらせる求め（shutdown）。
struct VideoShutdown {
    friend bool operator==(const VideoShutdown&, const VideoShutdown&) = default;
};

/// pa-video から pa-engine へのメッセージ。
using VideoToEngineMessage = std::variant<VideoHello, VideoHeartbeat>;

/// pa-engine から pa-video へのメッセージ。
using EngineToVideoMessage = std::variant<VideoShutdown>;

}  // namespace vocroz::video
