// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-host の終了コードと、エディターの見張りの間隔。
#pragma once

#include <chrono>

namespace vocroz::plugin_host_app {

inline constexpr int kExitOk = 0;
inline constexpr int kExitUsage = 2;
/// 標準入出力（制御メッセージのパイプ）を用意できなかった。
inline constexpr int kExitNoChannel = 3;

/// オペレーターがエディターのウィンドウを閉じたかを確かめる間隔。pa-engine の UI のボタンの
/// 表示が追いつけばよいので、人の操作の感覚で遅れを感じない程度にする。
inline constexpr std::chrono::milliseconds kEditorPollInterval{200};

}  // namespace vocroz::plugin_host_app
