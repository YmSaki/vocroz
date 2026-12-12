// SPDX-License-Identifier: AGPL-3.0-only
//
// 前回の pa-engine が正常に終了したかの判定と、実行の記録の形式。
// エンジンは起動時に「実行中」の記録を書き、正常に終わるときに「正常終了」の記録に書き換える。
// 次の起動で記録が「実行中」のままなら、前回は異常終了（クラッシュ、強制終了、電源断）とみなす。
// 正常終了の記録を書いた後の破棄の途中で落ちた場合に備え、記録には書いた時点で最も新しい
// クラッシュダンプの名前を残し、それより新しいダンプがあれば異常終了とみなす
// （docs/adr/0052-engine-lost-and-unclean-exit.md）。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vocroz::engine {

/// 前回の終わり方。
enum class PreviousExit {
    kNoRecord,  ///< 記録がない（初めての起動か、記録を消された）。知らせない
    kClean,    ///< 正常に終了した
    kUnclean,  ///< 異常終了した。再起動の後に UI へ警告する
};

/// 実行の記録の状態。
enum class RunState {
    kRunning,  ///< 実行中（起動時に書く）
    kClean,    ///< 正常終了（終了時に書く）
};

/// 実行の記録の本文を作る。
/// @param state       記録する状態
/// @param newest_dump 記録を書く時点で最も新しいクラッシュダンプの名前。なければ空
/// @return 記録の本文（行の形式のテキスト）
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string format_run_record(RunState state, std::string_view newest_dump);

/// 前回の終わり方を判定する。
/// 記録がなければ kNoRecord。記録が読めない形（書きかけで落ちたなど）か「実行中」なら kUnclean。
/// 「正常終了」でも、記録にあるダンプより新しいダンプがあれば kUnclean。
/// @param record     前回の実行の記録の本文。ファイルがなければ std::nullopt
/// @param crash_dir_files クラッシュダンプのフォルダにあるファイル名（ダンプ以外が混じってよい）
/// @return 前回の終わり方
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] PreviousExit judge_previous_exit(const std::optional<std::string>& record,
                                               const std::vector<std::string>& crash_dir_files);

/// 最も新しいクラッシュダンプの名前を返す。ダンプのファイル名は日時で始まるので、名前の順で選ぶ。
/// @param crash_dir_files クラッシュダンプのフォルダにあるファイル名（ダンプ以外が混じってよい）
/// @return 最も新しいダンプの名前。ダンプがなければ空
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string newest_crash_dump(const std::vector<std::string>& crash_dir_files);

}  // namespace vocroz::engine
