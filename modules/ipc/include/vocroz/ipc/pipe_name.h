// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine の名前付きパイプの名前の導出。
// remote-pa と pa-engine が同じ規則で名前を作れるよう、規則をここ 1 か所に置く。
// 名前は引数で渡さず、ユーザーと --data-dir から導出する（docs/adr/0007-launch-interface.md、
// docs/adr/0020-ipc-pipe-and-webui-bridge.md）。
#pragma once

#include <string>
#include <string_view>

namespace vocroz::ipc {

/// pa-engine の名前付きパイプの名前を作る。
/// 形式は `\\.\pipe\vocroz-engine-<SID>-<データフォルダのハッシュ>`。
/// ハッシュは、区切り文字を `\` にそろえて末尾の区切り文字を除き、ASCII の英字を小文字にした
/// UTF-8 のパスの FNV-1a（64 ビット、16 桁の小文字の 16 進数）。
/// Windows
/// のパスは大文字と小文字を区別しないので、表記の違いで別のエンジンにつながらないようにする。
/// @param user_sid      ログイン中ユーザーの SID の文字列（例: `S-1-5-21-...`）
/// @param data_dir_utf8 --data-dir の絶対パス（UTF-8）
/// @return パイプの名前（UTF-8）
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] std::string make_engine_pipe_name(std::string_view user_sid,
                                                std::string_view data_dir_utf8);

/// pa-engine と pa-video の間の制御のパイプの名前を作る（docs/adr/0046-video-architecture.md）。
/// 形式は `\\.\pipe\vocroz-video-<SID>-<データフォルダのハッシュ>`。ハッシュは
/// make_engine_pipe_name() と同じ規則で作るので、同じデータフォルダのエンジンと組になる。
/// @param user_sid      ログイン中ユーザーの SID の文字列（例: `S-1-5-21-...`）
/// @param data_dir_utf8 --data-dir の絶対パス（UTF-8）
/// @return パイプの名前（UTF-8）
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] std::string make_video_pipe_name(std::string_view user_sid,
                                               std::string_view data_dir_utf8);

/// データフォルダを識別する鍵（make_engine_pipe_name() の末尾のハッシュと同じ値）を作る。
/// 同じフォルダを指す表記（大文字と小文字、`/` と `\`、末尾の区切り文字）の違いで別の値に
/// ならないよう、make_engine_pipe_name() と同じ規則でそろえてからハッシュする。
/// remote-pa の単一インスタンスの範囲（docs/adr/0048-single-instance-forwarding.md）も、
/// エンジンのパイプと同じ規則でデータフォルダを見分けるためにこれを使う。
/// @param data_dir_utf8 --data-dir の絶対パス（UTF-8）
/// @return 16 桁の小文字の 16 進数
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] std::string make_data_dir_key(std::string_view data_dir_utf8);

}  // namespace vocroz::ipc
