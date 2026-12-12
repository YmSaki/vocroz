// SPDX-License-Identifier: AGPL-3.0-only
//
// アンインストールの途中で、利用者にセッションの終了を確かめるポート。
// 実装は apps/updater/src/win/（MSI のメッセージとして WixStdBA にモーダルで出させる）。
#pragma once

namespace vocroz::update::ports {

/// セッションの稼働中にアンインストールを続けるかの確認。
class UninstallPrompt {
public:
    virtual ~UninstallPrompt() = default;

    /// セッションを終了してアンインストールを続けるかを、モーダルの確認で尋ねる。
    /// 既定の選択はキャンセルにする（本番中の音を誤って止めないため）。
    /// @return 利用者が明示的に「続ける」を選んだときだけ true。取り消し、確認を出せなかった、
    /// 想定外の応答はすべて false。アンインストールを実行するスレッドから呼ぶ。
    [[nodiscard]] virtual bool confirm_ending_session() = 0;
};

}  // namespace vocroz::update::ports
