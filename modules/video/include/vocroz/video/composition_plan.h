// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成の幾何計算。シーンのレイヤーと、各ソースの最新のフレームの大きさから、何をどこへ描くか
// （ソースの切り取り範囲、キャンバスの描画範囲、不透明度）を画素で決める純粋関数。
// GPU の合成（Compositor の実装）はこの結果を描くだけにし、位置、クロップ、はみ出しの切り詰め、
// 描かないレイヤーの判断を Linux の CI で単体テストできるようにする。
#pragma once

#include <span>
#include <string>
#include <vector>

#include "vocroz/video/geometry.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_scene.h"

namespace vocroz::video {

/// 描けるソース（ACTIVE で、フレームが 1 枚以上届いている）のフレームの大きさ。
struct SourceFrameInfo {
    std::string source_id;
    Size size;

    friend bool operator==(const SourceFrameInfo&, const SourceFrameInfo&) = default;
};

/// 1 つのレイヤーの描き方（画素）。
struct LayerPlacement {
    std::string layer_id;
    std::string source_id;
    /// ソースのフレームから読む範囲（フレームの画素）。
    Rect source_rect;
    /// キャンバスに描く範囲（キャンバスの画素）。キャンバスの内側に切り詰め済み。
    Rect dest_rect;
    /// 不透明度（0 より大きく 1 以下）。
    double opacity = 1.0;

    friend bool operator==(const LayerPlacement&, const LayerPlacement&) = default;
};

/// シーンの描き方を決める。
/// 次のレイヤーは描かない（結果に含めない）: ソースが frames にない（LOST、PENDING、まだフレームが
/// ない）、不透明度が 0、クロップの後に何も残らない、キャンバスの外にある。
/// キャンバスからはみ出す部分は切り詰め、ソースの読む範囲も同じ割合で縮める。
/// @param scene  描くシーン。規則（VideoProduction）で検証済みであること
/// @param canvas キャンバス
/// @param frames 描けるソースのフレームの大きさ
/// @return 奥から手前の順の描き方
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能（pa-video の合成スレッドで使う）。
[[nodiscard]] std::vector<LayerPlacement> plan_composition(const VideoScene& scene,
                                                           const VideoCanvas& canvas,
                                                           std::span<const SourceFrameInfo> frames);

}  // namespace vocroz::video
