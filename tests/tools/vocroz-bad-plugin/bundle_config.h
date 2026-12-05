// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の VST3
// のバンドルの中にある設定ファイル（Contents/Resources/vocroz-bad-plugin.txt）を読む。
// 設定ファイルをバンドルの中に置くのは、書き換えるとバンドルの更新日時とサイズが変わり、
// pa-engine
// が次の起動か再スキャンでこのプラグインをスキャンし直すため（docs/adr/0032-plugin-catalog-and-loader.md）。
#pragma once

#include "bad_plugin_config.h"

namespace vocroz::tools {

/// 設定ファイルの名前。
inline constexpr const wchar_t* kBundleConfigFileName = L"vocroz-bad-plugin.txt";

/// このプラグインのバンドルの設定ファイルを読む。
/// ファイルがなければ既定値（異常なし）。誤りがあればデバッグ出力（OutputDebugString）に誤りを書き、
/// 既定値を返す。どの段階でも呼べるよう、JUCE を使わない。
/// @return 設定
/// スレッド安全（状態を持たない）。DLL の静的初期化からも呼べる。
[[nodiscard]] BadPluginConfig load_bundle_config() noexcept;

}  // namespace vocroz::tools
