// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のドメインの上限と、ほかのモジュールと共有する値（docs/adr/0046-video-architecture.md）。
#pragma once

#include <cstddef>
#include <cstdint>

namespace vocroz::video {

/// 映像と音声の共通の時間軸の刻み（1 秒あたり）。エンジンのサンプルクロック（48 kHz）と同じにし、
/// 音声のサンプル位置をそのまま、映像の時刻を丸めずにタイムスタンプとして書けるようにする。
inline constexpr std::int64_t kVideoTimescale = 48000;

/// ソースの数の上限。キャプチャはソースごとに GPU のメモリとスレッドプールの仕事を使うので、
/// 番組の素材として足りる数で抑える。1 つのソースは 1 つのイベントで送り、上限まであっても
/// UI のメッセージの上限に収まる。
inline constexpr std::size_t kMaxVideoSources = 32;

/// シーンの数の上限。
inline constexpr std::size_t kMaxVideoScenes = 32;

/// 1 つのシーンのレイヤーの数の上限。合成の 1 周期で描く数の上限で、レイヤーの数だけ描画の
/// 呼び出しが増える。1 つのシーンは 1 つのイベントで送るので、上限までのレイヤーを並べても
/// UI のメッセージの上限（64 KiB）に収まる数にする。
inline constexpr std::size_t kMaxVideoLayersPerScene = 16;

/// 表示名の上限（バイト）。
inline constexpr std::size_t kMaxVideoNameBytes = 128;

/// 取り込む対象の識別子（静止画の相対パス、実行ファイル名、ウィンドウのタイトル、モニターの
/// デバイス名）の上限（バイト）。UI の表示用の文字列の上限と同じにする。
inline constexpr std::size_t kMaxCaptureIdentifierBytes = 512;

/// ID の上限（バイト）。UI とエンジンが振る ID の上限と同じにする。
inline constexpr std::size_t kMaxVideoIdBytes = 64;

/// レイヤーの位置と大きさの上限（キャンバスの相対値）。キャンバスの 4 倍まで拡大でき、
/// 外側へ同じだけはみ出せる。これより大きな値は操作の誤りとみなす。
inline constexpr double kMaxLayerExtent = 4.0;

/// ソース、シーン、レイヤーの ID の接頭辞。UI が振る ID と、エンジンが振る ID（"ch1" など）が
/// 衝突しないよう、種類ごとに決める（docs/adr/0026-routing-staging.md と同じ振り方）。
inline constexpr const char* kVideoSourceIdPrefix = "src-";
inline constexpr const char* kVideoSceneIdPrefix = "scene-";
inline constexpr const char* kVideoLayerIdPrefix = "layer-";

}  // namespace vocroz::video
