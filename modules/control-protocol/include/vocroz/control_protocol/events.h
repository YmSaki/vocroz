// SPDX-License-Identifier: AGPL-3.0-only
//
// エンジンから UI へのメッセージ。
// UI
// の接続時に全状態のスナップショットを送り、以降は差分イベントで知らせる（オブザーバーパターン）。
// コマンドへの応答（Ack、Reject、GainAck）、メーターの統計値、通知もここに含める。
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/control_protocol/video_entities.h"

namespace vocroz::control_protocol {

/// 親機モードの全状態（mixer_snapshot）。
struct MixerSnapshotEvent {
    MixerSnapshot snapshot;
    friend bool operator==(const MixerSnapshotEvent&, const MixerSnapshotEvent&) = default;
};

/// 子機モードの全状態（client_snapshot）。
struct ClientSnapshotEvent {
    ClientSnapshot snapshot;
    friend bool operator==(const ClientSnapshotEvent&, const ClientSnapshotEvent&) = default;
};

/// セッションの状態が変わった（session_updated）。
struct SessionUpdated {
    SessionInfo session;
    friend bool operator==(const SessionUpdated&, const SessionUpdated&) = default;
};

/// ストリップが追加されたか、状態が変わった（channel_updated）。新しいストリップは末尾に並ぶ。
struct ChannelUpdated {
    ChannelStrip channel;
    friend bool operator==(const ChannelUpdated&, const ChannelUpdated&) = default;
};

/// ストリップが削除された（channel_removed）。
struct ChannelRemoved {
    std::string entity_id;
    friend bool operator==(const ChannelRemoved&, const ChannelRemoved&) = default;
};

/// Master の状態が変わった（master_updated）。
struct MasterUpdated {
    MasterStrip master;
    friend bool operator==(const MasterUpdated&, const MasterUpdated&) = default;
};

/// 承認待ちの一覧が変わった（pending_updated）。一覧全体を送る。
struct PendingUpdated {
    std::vector<PendingParticipant> pending;
    friend bool operator==(const PendingUpdated&, const PendingUpdated&) = default;
};

/// 子機の状態が変わった（client_updated）。
struct ClientUpdated {
    ClientSnapshot client;
    friend bool operator==(const ClientUpdated&, const ClientUpdated&) = default;
};

/// ルーティングの構成かステージングが変わった（routing_updated）。ルーティング全体を送る。
struct RoutingUpdated {
    RoutingInfo routing;
    friend bool operator==(const RoutingUpdated&, const RoutingUpdated&) = default;
};

/// バスかセンドのフェーダーかミュートが変わった（route_level_updated）。
struct RouteLevelUpdated {
    RouteLevel level;
    friend bool operator==(const RouteLevelUpdated&, const RouteLevelUpdated&) = default;
};

/// SRTP 外部出力の状態が変わった（external_output_updated）。
struct ExternalOutputUpdated {
    ExternalOutput external_output;
    friend bool operator==(const ExternalOutputUpdated&, const ExternalOutputUpdated&) = default;
};

/// プラグインのスキャンか挿入の状態が変わった（plugins_updated）。スナップショットの直後にも送る。
struct PluginsUpdated {
    PluginsInfo plugins;
    friend bool operator==(const PluginsUpdated&, const PluginsUpdated&) = default;
};

/// プラグインの一覧の 1 ページ（plugin_catalog_page）。一覧が変わったときと、スナップショットの
/// 後に、PluginsUpdated に続けて先頭から順に送る。
struct PluginCatalogPage {
    /// 一覧の世代（PluginsInfo::catalog_generation）。
    std::uint64_t generation = 0;
    /// このページの先頭の項目の、一覧の中の位置（0 から）。
    std::uint64_t offset = 0;
    /// kMaxPluginCatalogPageEntries 件まで。
    std::vector<PluginEntry> plugins;
    friend bool operator==(const PluginCatalogPage&, const PluginCatalogPage&) = default;
};

/// 録音の状態が変わった（recorder_updated）。録音中は経過時間と欠落を 1 秒ごとに送る。
struct RecorderUpdated {
    Recorder recorder;
    friend bool operator==(const RecorderUpdated&, const RecorderUpdated&) = default;
};

/// メディアプレイヤーの状態が変わった（media_player_updated）。再生中は位置を 250 ms ごとに送る。
struct MediaPlayerUpdated {
    MediaPlayer media_player;
    friend bool operator==(const MediaPlayerUpdated&, const MediaPlayerUpdated&) = default;
};

/// メディアのライブラリを作り直した（media_library_updated）。
struct MediaLibraryUpdated {
    std::vector<MediaFile> files;
    friend bool operator==(const MediaLibraryUpdated&, const MediaLibraryUpdated&) = default;
};

/// 映像全体（キャンバス、番組のシーン、ソースとシーンの一覧）が変わった（video_updated）。
/// スナップショットの直後にも、ソースとシーンに先立って送る。
struct VideoUpdated {
    VideoInfo video;
    friend bool operator==(const VideoUpdated&, const VideoUpdated&) = default;
};

/// 映像のソースが追加されたか、設定か取り込みの状態が変わった（video_source_updated）。
struct VideoSourceUpdated {
    VideoSource source;
    friend bool operator==(const VideoSourceUpdated&, const VideoSourceUpdated&) = default;
};

/// 映像のソースが削除された（video_source_removed）。
struct VideoSourceRemoved {
    std::string entity_id;
    friend bool operator==(const VideoSourceRemoved&, const VideoSourceRemoved&) = default;
};

/// シーンが追加されたか、名前、レイヤー、配置が変わった（video_scene_updated）。
struct VideoSceneUpdated {
    VideoScene scene;
    friend bool operator==(const VideoSceneUpdated&, const VideoSceneUpdated&) = default;
};

/// シーンが削除された（video_scene_removed）。
struct VideoSceneRemoved {
    std::string entity_id;
    friend bool operator==(const VideoSceneRemoved&, const VideoSceneRemoved&) = default;
};

/// 更新の確認と適用の状態が変わった（update_updated）。remote-pa が送る。
/// UI の hello を受けたときにも、スナップショットとは別にこのイベントで今の状態を送る。
struct UpdateUpdated {
    UpdateInfo update;
    friend bool operator==(const UpdateUpdated&, const UpdateUpdated&) = default;
};

/// 診断レポートの作成の状態が変わった（diagnostics_updated）。remote-pa が送る。
/// UI の hello を受けたときにも、スナップショットとは別にこのイベントで今の状態を送る。
/// 作り終えたら notice（code は diagnostic_report_created か diagnostic_report_failed）も送る
/// （docs/adr/0061-diagnostic-report-from-ui.md）。
struct DiagnosticsUpdated {
    DiagnosticsInfo diagnostics;
    friend bool operator==(const DiagnosticsUpdated&, const DiagnosticsUpdated&) = default;
};

/// 離散コマンドを適用した（ack）。
struct Ack {
    std::string request_id;
    /// 適用後の entity の revision。
    Revision applied_revision = 0;
    friend bool operator==(const Ack&, const Ack&) = default;
};

/// 離散コマンドを拒否した（reject）。
struct Reject {
    std::string request_id;
    ErrorCode error_code = ErrorCode::kEngineError;
    friend bool operator==(const Reject&, const Reject&) = default;
};

/// 連続値のコマンドを適用した（gain_ack）。同じ送り元の seq 以下のコマンドはすべて適用済み。
struct GainAck {
    std::string entity_id;
    Sequence seq = 0;
    /// 適用時点の entity の revision（連続値では進まない）。
    Revision applied_revision = 0;
    /// 適用した SetGain の送り元（SetGain の origin）。1 本の接続を複数の窓で共有するので、
    /// 窓はこれで自分の送った値への応答だけを受け取る。
    std::string origin;
    friend bool operator==(const GainAck&, const GainAck&) = default;
};

/// レイヤーの配置のドラッグを適用した（video_layer_geometry_ack）。同じ送り元の seq 以下の
/// SetVideoLayerGeometry はすべて適用済み。
struct VideoLayerGeometryAck {
    /// レイヤーの ID。
    std::string entity_id;
    Sequence seq = 0;
    /// 適用時点の、レイヤーを含むシーンの revision（ドラッグでは進まない）。
    Revision applied_revision = 0;
    /// 適用した SetVideoLayerGeometry の送り元。
    std::string origin;
    friend bool operator==(const VideoLayerGeometryAck&, const VideoLayerGeometryAck&) = default;
};

/// 1 つの entity のメーターの値。
struct MeterLevel {
    std::string entity_id;
    /// プリフェーダーのピーク（dBFS）。std::nullopt は無音。
    std::optional<double> peak_db;
    friend bool operator==(const MeterLevel&, const MeterLevel&) = default;
};

/// メーターの統計値（meters）。エンジンが 10〜30 Hz で送る。生の波形は送らない。
struct Meters {
    /// entity_id の昇順。
    std::vector<MeterLevel> levels;
    friend bool operator==(const Meters&, const Meters&) = default;
};

/// 1 本の受信ストリームの回線の観測値。
struct LinkStat {
    /// チャンネルストリップの entity_id。
    std::string entity_id;
    /// 実測の到着間隔のジッター（ms）。まだ測れていなければ std::nullopt。
    std::optional<double> jitter_ms;
    /// ジッターバッファの今の目標の深さ（ms）。再生していなければ std::nullopt。
    std::optional<double> buffer_ms;
    /// 直近の区間（link_stats の送信間隔）に再生したフレームのうち、遅れて届いて捨てた割合
    /// （0〜1）。目標レイテンシーを伸ばせば減る。区間に再生していなければ std::nullopt。
    std::optional<double> late_ratio;
    /// 直近の区間に再生したフレームのうち、届かずに PLC で補った割合（0〜1）。
    /// 目標レイテンシーを伸ばしても減らない。区間に再生していなければ std::nullopt。
    std::optional<double> loss_ratio;
    friend bool operator==(const LinkStat&, const LinkStat&) = default;
};

/// 回線の観測値（link_stats）。エンジンが 1 Hz ほどで送る。観測値なので revision を持たない。
struct LinkStats {
    /// entity_id の昇順。
    std::vector<LinkStat> stats;
    friend bool operator==(const LinkStats&, const LinkStats&) = default;
};

/// エンジンからの通知（notice）。UI は非モーダルのトーストで表示する。
struct Notice {
    NoticeSeverity severity = NoticeSeverity::kInfo;
    /// 通知の種別。UI の文字列リソースのキー（notice.<code>）に対応する。英小文字、数字、_ だけ。
    std::string code;
    /// 文言に埋め込む値（参加者名など）。
    std::map<std::string, std::string> params;
    friend bool operator==(const Notice&, const Notice&) = default;
};

/// 子機モードの既存のウィンドウに、2 つ目の起動から招待が渡された（invite_received）。
/// UI は招待の入力欄に入れるだけで、自動では参加しない（docs/adr/0006-invite-url-scheme.md、
/// docs/adr/0048-single-instance-forwarding.md）。中身の検証は参加のときに session が行う。
struct InviteReceived {
    /// 招待 URL か招待コード（--join か vocroz:// の引数のまま）。
    std::string invite;
    friend bool operator==(const InviteReceived&, const InviteReceived&) = default;
};

/// 映像のプロセスの状態が変わった（video_process_updated）。観測値なので revision を持たない。
/// 自動の再起動の上限を超えて FAILED になったときは、notice（code は video_process_failed）も送る
/// （docs/adr/0046-video-architecture.md）。
struct VideoProcessUpdated {
    VideoProcessState state = VideoProcessState::kStopped;
    friend bool operator==(const VideoProcessUpdated&, const VideoProcessUpdated&) = default;
};

/// 番組の映像の録画の状態が変わった（video_recorder_updated）。UI
/// の接続時は映像の全体に続けて送る。
struct VideoRecorderUpdated {
    VideoRecorder recorder;
    friend bool operator==(const VideoRecorderUpdated&, const VideoRecorderUpdated&) = default;
};

/// 映像の外部出力の状態が変わった（video_output_updated）。UI の接続時は映像の録画に続けて送る。
/// 失敗と接続テストの結果は notice（code は video_output_ で始まる）も送る
/// （docs/adr/0046-video-architecture.md）。
struct VideoOutputUpdated {
    VideoOutput output;
    friend bool operator==(const VideoOutputUpdated&, const VideoOutputUpdated&) = default;
};

/// 番組の映像のプレビューの縮小画像（video_preview）。SetVideoPreview で購読している間、最大 10 fps
/// で送る。観測値なので revision を持たず、エンジンは最新の 1 枚だけを持って送る。ほかの窓にも
/// 届くが、Production Editor の窓以外は無視する（docs/adr/0046-video-architecture.md）。
struct VideoPreview {
    /// 480×270 の JPEG を Base64（RFC 4648、パディングあり）にした文字列。UI は
    /// createImageBitmap で Canvas に描く。
    std::string jpeg_base64;
    friend bool operator==(const VideoPreview&, const VideoPreview&) = default;
};

/// UI ホスト（親機モードの remote-pa）が、pa-engine との経路を失ったことを UI に知らせる
/// （engine_lost）。pa-engine は送らない。UI は表示している状態を捨て、エンジンの停止と再接続中を
/// 表示する。再接続したら UI ホストが画面を読み込み直し、hello からやり直させる
/// （docs/adr/0052-engine-lost-and-unclean-exit.md）。
struct EngineLost {
    friend bool operator==(const EngineLost&, const EngineLost&) = default;
};

/// エンジンから UI へのメッセージ。
using EngineToUiMessage =
    std::variant<MixerSnapshotEvent, ClientSnapshotEvent, SessionUpdated, ChannelUpdated,
                 ChannelRemoved, MasterUpdated, PendingUpdated, ClientUpdated, RoutingUpdated,
                 RouteLevelUpdated, ExternalOutputUpdated, PluginsUpdated, PluginCatalogPage,
                 RecorderUpdated, MediaPlayerUpdated, MediaLibraryUpdated, UpdateUpdated, Ack,
                 Reject, GainAck, Meters, LinkStats, Notice, InviteReceived, VideoUpdated,
                 VideoSourceUpdated, VideoSourceRemoved, VideoSceneUpdated, VideoSceneRemoved,
                 VideoLayerGeometryAck, VideoProcessUpdated, VideoRecorderUpdated, VideoPreview,
                 EngineLost, VideoOutputUpdated, DiagnosticsUpdated>;

}  // namespace vocroz::control_protocol
