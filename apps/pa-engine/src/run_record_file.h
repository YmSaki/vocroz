// SPDX-License-Identifier: AGPL-3.0-only
//
// 実行の記録のファイル（<data-dir>\pa-engine.run）の読み書き。
// 起動時に前回の終わり方を判定して「実行中」を書き、正常に終わるときに「正常終了」を書く。
// 判定の規則と記録の形式は previous_exit.h の純粋関数が持ち、ここはファイルの入出力だけを行う
// （docs/adr/0052-engine-lost-and-unclean-exit.md）。
#pragma once

#include <filesystem>
#include <string_view>

#include "vocroz/common/ports/logger.h"

#include "previous_exit.h"

namespace vocroz::engine {

/// 実行の記録のファイル名（データフォルダの直下）。
inline constexpr std::string_view kRunRecordFileName = "pa-engine.run";

/// 実行の記録のファイル。
/// スレッド安全性: コントロールスレッド（メインスレッド）からだけ呼ぶ。
class RunRecordFile {
public:
    /// @param record_file 記録のファイルのパス
    /// @param crash_dir   クラッシュダンプのフォルダ（なくてよい）
    /// @param logger      書けなかったときの記録先。このオブジェクトより長く生存させる
    RunRecordFile(std::filesystem::path record_file, std::filesystem::path crash_dir,
                  common::Logger& logger);

    /// 前回の終わり方を判定し、今回の「実行中」の記録を書く。単一起動の印を取った後に 1 回だけ
    /// 呼ぶ（2 つ目のエンジンが、動いているエンジンの記録を書き換えないため）。
    /// 記録を書けなくても起動は止めない（次の起動で知らせられないだけなので）。
    /// @return 前回の終わり方
    [[nodiscard]] PreviousExit begin();

    /// 「正常終了」の記録を書く。begin() の後、プロセスを正常に終える直前に呼ぶ。
    /// begin() を呼んでいなければ何もしない。
    void mark_clean();

private:
    void write(RunState state);

    std::filesystem::path record_file_;
    std::filesystem::path crash_dir_;
    common::Logger& logger_;
    bool begun_ = false;
};

}  // namespace vocroz::engine
