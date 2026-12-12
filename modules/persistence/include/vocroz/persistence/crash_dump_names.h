// SPDX-License-Identifier: AGPL-3.0-only
//
// クラッシュダンプのファイル名の規則（docs/adr/0008-runtime-behavior.md）。
// ダンプは <data-dir>\crash\<プロセス名>-YYYYMMDD-HHMMSS-<pid>.dmp に書く。pa-engine と remote-pa
// は 同じフォルダを使うので、接頭辞（<プロセス名>-）でプロセスを見分ける。
// 名前の規則はこのモジュールが持ち、前回の異常終了の判定（pa-engine の previous_exit）も
// これでダンプを見分ける（docs/adr/0052-engine-lost-and-unclean-exit.md）。
#pragma once

#include <string>
#include <string_view>

namespace vocroz::persistence {

/// プロセスのダンプのファイル名の接頭辞（"<プロセス名>-"）を返す。
/// @param process_name プロセス名（"pa-engine"、"remote-pa"）
/// @return 接頭辞
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string crash_dump_file_prefix(std::string_view process_name);

/// そのプロセスのクラッシュダンプのファイル名（接頭辞と拡張子が一致し、その間が空でない）かを返す。
/// @param file_name   ファイル名
/// @param file_prefix crash_dump_file_prefix() の値
/// @return そのプロセスのダンプなら true
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_crash_dump_name(std::string_view file_name,
                                      std::string_view file_prefix) noexcept;

}  // namespace vocroz::persistence
