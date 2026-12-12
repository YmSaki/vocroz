// SPDX-License-Identifier: AGPL-3.0-only
//
// UI とスナップショットで使う、エンジンが振る固定の entity_id。
// session がスナップショットとコマンドの照合に使い、pa-engine のミキサーの組み立てが
// ルーティングの送り元と送り先（"master" など）を引くのに使う。同じ値を 2 か所に書かないよう、
// ここで 1 か所に定める。UI のフェイクエンジンも同じ値を使う。
#pragma once

namespace vocroz::session {

/// セッション全体の entity_id。
inline constexpr const char* kSessionEntityId = "session";

/// Master ストリップの entity_id。ルーティングのセンドの送り元と送り先にもなる。
inline constexpr const char* kMasterEntityId = "master";

/// 子機モードの entity_id。
inline constexpr const char* kClientEntityId = "client";

/// ルーティング全体の entity_id。
inline constexpr const char* kRoutingEntityId = "routing";

/// SRTP 外部出力の entity_id。
inline constexpr const char* kExternalOutputEntityId = "external_output";

/// プラグインのスキャンと挿入の状態の entity_id（docs/adr/0042-plugin-insert.md）。
inline constexpr const char* kPluginsEntityId = "plugins";

/// 録音の entity_id（docs/adr/0043-recording-and-media-player.md）。
inline constexpr const char* kRecorderEntityId = "recorder";

/// メディアプレイヤーの entity_id。
inline constexpr const char* kMediaPlayerEntityId = "media_player";

/// 映像の番組全体（キャンバス、番組のシーン、ソースとシーンの一覧）の entity_id
/// （docs/adr/0046-video-architecture.md）。
inline constexpr const char* kVideoEntityId = "video";

/// 番組の映像の録画の entity_id（docs/adr/0046-video-architecture.md）。
inline constexpr const char* kVideoRecorderEntityId = "video_recorder";

/// 映像の外部出力（SRT）の entity_id（docs/adr/0046-video-architecture.md）。
inline constexpr const char* kVideoOutputEntityId = "video_output";

}  // namespace vocroz::session
