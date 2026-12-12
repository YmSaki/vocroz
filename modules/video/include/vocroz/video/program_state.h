// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine が pa-video へ送る、映像の処理に要る状態（docs/adr/0046-video-architecture.md）。
// 状態の正本は pa-engine（session の VideoProduction）にあり、pa-video は受け取った状態のとおりに
// 取り込み、合成するだけの実行役で、保存すべき状態を持たない。
//
// 送るのは、キャンバス、すべてのソースの取り込む対象、番組に出ているシーンだけにする。
// - ソースは番組に出ていないものも送る。番組に出ていないシーンのソースも取り込んでおき、
//   シーンを切り替えた瞬間から描けるようにするため（取り込みの開始には数フレームかかる）。
//   取り込みの状態（ACTIVE、LOST）を UI に示すためにも、すべてのソースを取り込む
// - 番組に出ていないシーンは送らない。pa-video が描くのは番組のシーンだけで、送ると上限まで
//   シーンを作ったときにパイプのメッセージの上限を超えるため
// - ソースの表示名は送らない。pa-video は使わず、メッセージを小さく保つため
// - メディアフォルダ（録音の設定のフォルダ）を送る。静止画のソースはこのフォルダからの相対パスで、
//   pa-video は利用者が録音の設定でフォルダを変えたら、新しいフォルダから読み直す
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_production.h"
#include "vocroz/video/video_scene.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video {

/// pa-video が描くための状態。
struct VideoProgramState {
    VideoCanvas canvas;
    /// すべてのソース（表示名は空）。
    std::vector<VideoSource> sources;
    /// 番組に出ているシーン（表示名は空）。std::nullopt は黒い画面。
    std::optional<VideoScene> program;
    /// メディアフォルダの絶対パス（UTF-8）。静止画のソースはここからの相対パスで読む。
    /// 空なら静止画を読めない（LOST にする）。
    std::string media_folder;

    friend bool operator==(const VideoProgramState&, const VideoProgramState&) = default;
};

/// 番組の状態から、pa-video へ送る状態を作る。
/// @param snapshot     番組の状態（VideoProduction::snapshot()）
/// @param media_folder メディアフォルダの絶対パス（UTF-8）
/// @return pa-video へ送る状態。番組のシーンが snapshot にないときは黒い画面にする
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] VideoProgramState make_program_state(const ProductionSnapshot& snapshot,
                                                   std::string media_folder);

}  // namespace vocroz::video
