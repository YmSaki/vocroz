// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa から pa-updater を起動するポート。UpdateMonitor が使い、実装は
// apps/pa-desktop/src/win/（CreateProcessW）。テストでは FakeUpdaterLauncher に差し替える。
#pragma once

#include <optional>
#include <string>

namespace vocroz::update::ports {

/// 終了した pa-updater --check の結果。
struct UpdaterExit {
    /// 終了コード（updater_exit_code.h）。
    int code = 0;
    /// 標準出力の先頭（実装が上限で切ったもの）。新しい版があればそのバージョンの 1 行。
    std::string output;
};

/// pa-updater の起動。
/// スレッド安全性: すべて同じスレッド（remote-pa の JUCE のメッセージスレッド）から呼ぶ。
class UpdaterLauncher {
public:
    virtual ~UpdaterLauncher() = default;

    /// pa-updater --check を起動し、終了を待たずに戻る。
    /// @return 起動できたら true。実行ファイルがないなど起動できなければ false
    [[nodiscard]] virtual bool start_check() = 0;

    /// start_check() で起動した確認が終わったかを調べる。ブロックしない。
    /// @return 終わっていれば結果。実行中か、起動していなければ std::nullopt。
    ///         結果は 1 回だけ返す
    [[nodiscard]] virtual std::optional<UpdaterExit> poll_check() = 0;

    /// pa-updater --apply --restart を起動し、終了を待たずに戻る。適用と再起動は pa-updater
    /// が行い、呼び出し側はこの後アプリを終える。
    /// @return 起動できたら true
    [[nodiscard]] virtual bool start_apply() = 0;
};

}  // namespace vocroz::update::ports
