// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa の単一インスタンスの範囲の名前の導出（docs/adr/0007-launch-interface.md、
// docs/adr/0048-single-instance-forwarding.md）。
// 範囲は「ユーザー × --data-dir × モード」で、名前付きミューテックスと引数を渡すパイプの名前は
// どちらもこの名前から作る。OS に依存しない純粋関数にして、Linux の CI でも確かめる。
#pragma once

#include <string>
#include <string_view>

#include "launch_options.h"

namespace vocroz::pa_desktop {

/// 単一インスタンスの範囲の名前を作る。
/// 形式は `vocroz-remote-pa-<host|client>-<SID>-<データフォルダの鍵>`。データフォルダの鍵は
/// pa-engine のパイプの名前と同じ規則（ipc::make_data_dir_key()）で作り、表記の違い（大文字と
/// 小文字、区切り文字）で別の範囲にならないようにする。
/// 名前には `\` を含めない（ミューテックスの名前空間 `Local\` の後ろに付けるため）。
/// @param user_sid      ログイン中ユーザーの SID の文字列（例: `S-1-5-21-...`）
/// @param data_dir_utf8 --data-dir の絶対パス（UTF-8）
/// @param mode          動作モード。親機モードと子機モードは別の範囲で、同時に起動できる
/// @return 範囲の名前（ASCII）
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::string make_instance_scope_name(std::string_view user_sid,
                                                   std::string_view data_dir_utf8, Mode mode);

}  // namespace vocroz::pa_desktop
