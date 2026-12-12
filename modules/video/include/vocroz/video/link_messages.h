// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間の制御のパイプで運ぶメッセージの DTO と、死活監視の約束の値
// （docs/adr/0046-video-architecture.md）。JSON の形は src/wire/link_message_codec で 1 か所に
// 定義し、両方のプロセスで同じコードを使う（AGENTS.md 4.4）。
// 統計などのメッセージは、それを使う WP で足す。
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>

#include "vocroz/video/program_state.h"
#include "vocroz/video/recording_status.h"
#include "vocroz/video/source_status.h"
#include "vocroz/video/stream_output.h"

namespace vocroz::video {

/// メッセージの形式の版。形式を変えたら上げる。pa-engine と pa-video は同じフォルダから起動する
/// ので普通は一致するが、食い違ったら pa-engine はその pa-video を使わない。
/// 2: 番組の状態、プレビュー、ソースの取り込みの状態を足した（V5）。
/// 3: 録画の開始と停止、録画の状態、異常終了した録画の復旧を足した（V7）。
/// 4: 外部出力の開始と停止、接続テスト、外部出力の状態を足した（V8）。
inline constexpr std::uint32_t kLinkProtocolVersion = 4;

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

/// 番組の状態（state）。pa-engine は pa-video の hello を受けたときと、状態が変わるたびに、
/// 全体を送る。差分にしないのは、pa-video が起動し直しても送り直すだけで済むようにするため
/// （pa-video は状態を持たない）。
struct VideoStateUpdate {
    VideoProgramState state;
    friend bool operator==(const VideoStateUpdate&, const VideoStateUpdate&) = default;
};

/// プレビューを作るかの切り替え（set_preview）。UI がプレビューを購読している間だけ作る。
/// pa-video は起動時は作らない。
struct VideoPreviewRequest {
    bool enabled = false;
    friend bool operator==(const VideoPreviewRequest&, const VideoPreviewRequest&) = default;
};

/// ソースの取り込みの状態の知らせ（source_status）。event は kAcquired、kLost、kUnsupported の
/// どれか（kReset は pa-engine が自分で起こすもので、pa-video は送らない）。
struct VideoSourceReport {
    std::string source_id;
    SourceStatusEvent event = SourceStatusEvent::kLost;
    friend bool operator==(const VideoSourceReport&, const VideoSourceReport&) = default;
};

/// プレビューの縮小画像（preview）。kMaxPreviewJpegBytes までの JPEG を Base64（RFC 4648、
/// パディングあり）にした文字列で持つ。pa-engine は復号せずにそのまま UI へ渡す。
/// 作るときは make_preview_frame() を使う。
struct VideoPreviewFrame {
    std::string jpeg_base64;
    friend bool operator==(const VideoPreviewFrame&, const VideoPreviewFrame&) = default;
};

/// 録画を始める求め（start_recording）。pa-engine がメディアフォルダの中にテイクのフォルダを作り、
/// その中のファイルのパスを渡す。pa-video はファイルと録画中の目印を作り、番組の映像と、
/// 共有メモリのリングの音声を書く。結果は VideoRecordingReport で知らせる。
/// pa-video は起動時と起動し直した後は録画していない（自動では再開しない）。
struct VideoRecordingStart {
    /// 録画のファイルの絶対パス（UTF-8）。is_valid_recording_path() を満たす。
    std::string path;
    friend bool operator==(const VideoRecordingStart&, const VideoRecordingStart&) = default;
};

/// 録画を止める求め（stop_recording）。録画していなければ何もしない。
struct VideoRecordingStop {
    friend bool operator==(const VideoRecordingStop&, const VideoRecordingStop&) = default;
};

/// 異常終了した録画の復旧の求め（recover_recording）。pa-engine は起動時と、録画中の pa-video が
/// 落ちた後に、目印の残っている録画のファイルを 1 つずつ渡す。結果は VideoRecoveryReport で
/// 知らせる。
struct VideoRecoveryRequest {
    /// 録画のファイルの絶対パス（UTF-8）。is_valid_recording_path() を満たす。
    std::string path;
    friend bool operator==(const VideoRecoveryRequest&, const VideoRecoveryRequest&) = default;
};

/// 録画の状態の知らせ（recording）。
struct VideoRecordingReport {
    /// 録画のファイルのパス（VideoRecordingStart で受け取ったもの）。
    std::string path;
    RecordingEvent event = RecordingEvent::kStopped;
    /// kFailed のときの理由。ほかの event では std::nullopt。
    std::optional<RecordingFailure> failure;
    friend bool operator==(const VideoRecordingReport&, const VideoRecordingReport&) = default;
};

/// 復旧の結果の知らせ（recovered）。
struct VideoRecoveryReport {
    /// 録画のファイルのパス（VideoRecoveryRequest で受け取ったもの）。
    std::string path;
    RecoveryOutcome outcome = RecoveryOutcome::kFailed;
    friend bool operator==(const VideoRecoveryReport&, const VideoRecoveryReport&) = default;
};

/// 外部出力を始める求め（start_stream）。pa-engine が保存した設定と passphrase から宛先を作る。
/// passphrase を含むので、pa-engine も pa-video もこのメッセージをログに出さない（パイプは
/// 同じユーザーだけが開ける ACL で守られている）。結果は VideoStreamReport で知らせる。
/// pa-video は起動時と起動し直した後は送っていない（自動では再開しない）。
struct VideoStreamStart {
    /// 宛先。is_valid_stream_target() を満たす。
    StreamTarget target;
    friend bool operator==(const VideoStreamStart&, const VideoStreamStart&) = default;
};

/// 外部出力を止める求め（stop_stream）。送っていなければ何もしない。
struct VideoStreamStop {
    friend bool operator==(const VideoStreamStop&, const VideoStreamStop&) = default;
};

/// 外部出力の接続テストの求め（test_stream）。受信側に接続できるかだけを確かめる。
struct VideoStreamTest {
    /// 宛先。is_valid_stream_target() を満たす。
    StreamTarget target;
    friend bool operator==(const VideoStreamTest&, const VideoStreamTest&) = default;
};

/// 外部出力の状態の知らせ（stream）。
struct VideoStreamReport {
    StreamEvent event = StreamEvent::kStopped;
    /// kFailed と kTestFailed のときの理由。ほかの event では std::nullopt。
    std::optional<StreamFailure> failure;
    friend bool operator==(const VideoStreamReport&, const VideoStreamReport&) = default;
};

/// pa-video から pa-engine へのメッセージ。
using VideoToEngineMessage =
    std::variant<VideoHello, VideoHeartbeat, VideoSourceReport, VideoPreviewFrame,
                 VideoRecordingReport, VideoRecoveryReport, VideoStreamReport>;

/// pa-engine から pa-video へのメッセージ。
using EngineToVideoMessage =
    std::variant<VideoShutdown, VideoStateUpdate, VideoPreviewRequest, VideoRecordingStart,
                 VideoRecordingStop, VideoRecoveryRequest, VideoStreamStart, VideoStreamStop,
                 VideoStreamTest>;

}  // namespace vocroz::video
