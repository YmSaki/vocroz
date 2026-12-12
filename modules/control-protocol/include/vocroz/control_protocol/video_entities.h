// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の状態の DTO（docs/adr/0046-video-architecture.md）。
// entity は、映像全体（"video"。キャンバス、番組のシーン、ソースとシーンの一覧）、ソース
// （"src-" で始まる ID）、シーン（"scene-" で始まる ID）の 3 種類。ソースとシーンの ID は UI が
// 振り、レイヤーの ID（"layer-" で始まる）はすべてのシーンを通して一意にする。
// ソースとシーンは 1 つずつ別のイベントで送り、ミキサーのスナップショットには入れない。上限まで
// 並べると 1 メッセージの上限（kMaxMessageBytes）を超えるため。
// 値の規則（ID の形式、上限、配置の範囲、選べるキャンバス）は video のドメインが判断し、
// ここではメッセージとして読める形かだけを確かめる。
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"

namespace vocroz::control_protocol {

/// 合成の大きさとフレームレート。1920×1080 か 1280×720、30 か 60 fps。
struct VideoCanvas {
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t fps = 30;

    friend bool operator==(const VideoCanvas&, const VideoCanvas&) = default;
};

/// ソースの設定（UI が送る部分）。種類に関係のない識別子の欄は空にする。
struct VideoSourceConfig {
    std::string name;
    VideoSourceKind kind = VideoSourceKind::kStillImage;
    /// STILL_IMAGE: メディアフォルダからの相対パス（区切りは "/"）。
    std::string path;
    /// WINDOW: 実行ファイル名。
    std::string window_executable;
    /// WINDOW: ウィンドウのタイトル。
    std::string window_title;
    /// DISPLAY: モニターのデバイス名。
    std::string display_device;
    /// WINDOW と DISPLAY: マウスカーソルを含める。
    bool capture_cursor = false;

    friend bool operator==(const VideoSourceConfig&, const VideoSourceConfig&) = default;
};

/// ソース。revision は設定の変更で進む。取り込みの状態（status）は観測値なので進まない。
struct VideoSource {
    std::string entity_id;
    Revision revision = 0;
    VideoSourceConfig config;
    VideoSourceStatus status = VideoSourceStatus::kPending;

    friend bool operator==(const VideoSource&, const VideoSource&) = default;
};

/// レイヤーの配置。位置と大きさはキャンバスの幅と高さを 1 とする相対値、クロップはソースの
/// フレームの幅と高さを 1 とする相対値、不透明度は 0〜1。
struct VideoLayerGeometry {
    double x = 0.0;
    double y = 0.0;
    double width = 1.0;
    double height = 1.0;
    double crop_left = 0.0;
    double crop_top = 0.0;
    double crop_right = 0.0;
    double crop_bottom = 0.0;
    double opacity = 1.0;

    friend bool operator==(const VideoLayerGeometry&, const VideoLayerGeometry&) = default;
};

/// レイヤー 1 つ。
struct VideoLayer {
    /// "layer-" で始まる ID。すべてのシーンを通して一意。
    std::string layer_id;
    std::string source_id;
    VideoLayerGeometry geometry;

    friend bool operator==(const VideoLayer&, const VideoLayer&) = default;
};

/// シーンの設定（UI が送る部分）。
struct VideoSceneConfig {
    std::string name;
    /// 奥から手前の順（Z-order）。
    std::vector<VideoLayer> layers;

    friend bool operator==(const VideoSceneConfig&, const VideoSceneConfig&) = default;
};

/// シーン。revision は名前とレイヤーの離散の変更（追加、削除、Z-order）で進む。レイヤーの配置の
/// ドラッグ（SetVideoLayerGeometry）とソースの削除に伴うレイヤーの削除では、ドラッグは進めず、
/// 削除は進める。
struct VideoScene {
    std::string entity_id;
    Revision revision = 0;
    VideoSceneConfig config;

    friend bool operator==(const VideoScene&, const VideoScene&) = default;
};

/// 映像全体。entity_id は "video"。revision はキャンバス、番組のシーン、ソースとシーンの追加と
/// 削除で進む。
struct VideoInfo {
    std::string entity_id;
    Revision revision = 0;
    VideoCanvas canvas;
    /// 番組に出ているシーン。null は黒い画面。
    std::optional<std::string> program_scene_id;
    /// ソースの ID（追加した順）。
    std::vector<std::string> source_ids;
    /// シーンの ID（追加した順）。
    std::vector<std::string> scene_ids;

    friend bool operator==(const VideoInfo&, const VideoInfo&) = default;
};

/// 番組の映像の録画。entity_id は "video_recorder"。revision は録画の開始と停止（失敗による停止を
/// 含む）と、結果の変化で進む（docs/adr/0046-video-architecture.md）。
struct VideoRecorder {
    std::string entity_id;
    Revision revision = 0;
    VideoRecorderState state = VideoRecorderState::kStopped;
    /// 録画中か直前の録画のテイク（メディアフォルダの中のフォルダ名）。まだなければ std::nullopt。
    /// ファイルはテイクの中の 01-Program.mp4。
    std::optional<std::string> take;
    /// 直前の録画の結果。録画中か、まだ録画していなければ std::nullopt。
    std::optional<VideoRecorderResult> last_result;

    friend bool operator==(const VideoRecorder&, const VideoRecorder&) = default;
};

/// 映像の外部出力（SRT）の設定。passphrase は秘密情報なので含めない（SetVideoOutputPassphrase で
/// 別に渡す）。
struct VideoOutputConfig {
    /// 受信側のホスト名か IP アドレス。空なら未設定。
    std::string host;
    /// 受信側の UDP ポート。
    std::uint16_t port = kDefaultVideoOutputPort;
    /// SRT の latency（ms）。kMinVideoOutputLatencyMs〜kMaxVideoOutputLatencyMs。
    std::uint32_t latency_ms = kDefaultVideoOutputLatencyMs;
    VideoOutputKeyLength key_length = VideoOutputKeyLength::kAes128;
    /// SRT の stream ID。空なら送らない。配信の鍵を入れる受信側があるので、ログには出さない。
    std::string stream_id;

    friend bool operator==(const VideoOutputConfig&, const VideoOutputConfig&) = default;
};

/// 映像の外部出力。entity_id は "video_output"。revision は設定、passphrase の設定、送信の開始と
/// 停止、接続テストの開始と、映像のプロセスから届いた状態と結果の変化で進む
/// （docs/adr/0046-video-architecture.md）。
struct VideoOutput {
    std::string entity_id;
    Revision revision = 0;
    VideoOutputConfig config;
    /// passphrase が設定済みなら true。passphrase そのものは UI に返さない。
    bool passphrase_configured = false;
    /// 初期ミュートと同じ考え方で、既定値は STOPPED。
    VideoOutputState state = VideoOutputState::kStopped;
    /// 直前の開始、送信、接続テストの結果。まだなければ std::nullopt。
    std::optional<VideoOutputResult> last_result;

    friend bool operator==(const VideoOutput&, const VideoOutput&) = default;
};

}  // namespace vocroz::control_protocol
