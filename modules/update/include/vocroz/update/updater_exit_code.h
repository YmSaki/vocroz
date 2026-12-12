// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-updater の終了コード。pa-updater が返し、remote-pa が結果の判断に使う契約なので、
// 両者が同じ定義を引けるようにここだけで定義する（docs/adr/0013-installer-and-updater.md）。
#pragma once

namespace vocroz::update {

/// 適用した、または更新がなかった。
inline constexpr int kUpdaterExitOk = 0;
/// 致命的なエラー（通信の失敗を含む）。
inline constexpr int kUpdaterExitFatal = 1;
/// 引数の誤り（docs/adr/0007-launch-interface.md と同じ値）。
inline constexpr int kUpdaterExitUsage = 2;
/// --check で新しい版をダウンロードし、検証した。標準出力の 1 行目にその版のバージョンを書く。
inline constexpr int kUpdaterExitUpdateStaged = 10;
/// セッションの稼働中なので適用しなかった。
inline constexpr int kUpdaterExitBlockedBySession = 20;
/// 検証に失敗し、パッケージを破棄した。
inline constexpr int kUpdaterExitRejected = 21;
/// 起動確認などに失敗し、旧版に戻した。
inline constexpr int kUpdaterExitRolledBack = 22;

}  // namespace vocroz::update
