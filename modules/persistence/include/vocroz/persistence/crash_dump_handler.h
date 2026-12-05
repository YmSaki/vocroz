// SPDX-License-Identifier: AGPL-3.0-only
//
// 未処理の例外でミニダンプを書くクラッシュハンドラー（Windows だけ）。
// pa-engine と remote-pa（親機モードと子機モード）が同じ規則で使う。
// ダンプは <data-dir>\crash\<プロセス名>-YYYYMMDD-HHMMSS-<pid>.dmp に書き、プロセスごとに最新の 5
// 件だけを
// 残す。自動送信はしない（docs/adr/0008-runtime-behavior.md）。ダンプには音声バッファや鍵が
// 含まれうるので、内容は最小限（MiniDumpWithDataSegs。ヒープを含めない）にとどめる。
// データフォルダの下の置き場所と保持の規則はこのモジュールが持つので、ハンドラーもここに置く。
#pragma once

#include <filesystem>
#include <string_view>

#include "vocroz/common/ports/logger.h"

namespace vocroz::persistence {

#ifdef _WIN32
/// クラッシュハンドラーを登録する。プロセスに 1 回だけ、ほかのスレッドを始める前に呼ぶ。
/// 登録の前に、そのプロセスの古いダンプを消して 4 件にする（次のクラッシュで 5 件になる）。
/// Windows のエラー報告のダイアログも止める（閉じられるまでプロセスが残らないように）。
/// フォルダを作れないなどで書けないときは、ログに残して登録しない（起動は止めない）。
/// @param crash_dir    ダンプの置き場所（crash_dump_directory() の値）。なければ作る
/// @param process_name ファイル名の接頭辞にするプロセス名（"pa-engine"、"remote-pa"）。
///                     英数字とハイフンだけ。ほかのプロセスのダンプと見分けるのに使う
/// @param logger       フォルダを作れなかったときなどの記録先
/// スレッド安全性: メインスレッドから起動時に 1 回だけ呼ぶ。
void install_minidump_crash_handler(const std::filesystem::path& crash_dir,
                                    std::string_view process_name, common::Logger& logger);
#endif

}  // namespace vocroz::persistence
