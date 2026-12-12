// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機モードと子機モードで共通の、更新の確認と適用の組み立て（Windows で JUCE を使うビルドだけ）。
// pa-updater の起動（Win32UpdaterLauncher）、判断と UI とのやり取り（UpdateGate）、1 秒ごとの
// 見回りのタイマーをまとめて持つ（docs/adr/0013-installer-and-updater.md）。
// モードは UI 側の経路を attach() で包み、戻り値の経路を中継（親機）か UiBridge（子機）に渡す。
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/steady_clock.h"
#include "vocroz/control_protocol/ports/message_channel.h"

#include "update_gate.h"
#include "win/win32_updater_launcher.h"

namespace vocroz::pa_desktop {

/// 更新の確認と適用の組み立て。
/// スレッド安全性: JUCE のメッセージスレッドで作り、使い、破棄する。
class UpdateService {
public:
    /// @param updater_executable pa-updater.exe のパス（remote-pa と同じフォルダ）
    /// @param data_dir データフォルダ（絶対パス）
    /// @param restart_args 再起動のときに起動スタブへ渡す引数（restart_arguments()）
    /// @param automatic_checks 起動時と 24 時間ごとに確認するか（--no-update-check で false）
    /// @param quit アプリを終える。更新の適用を始めたときに呼ぶ
    /// @param logger ログの出力先。このオブジェクトより長く生存させる
    UpdateService(std::filesystem::path updater_executable, const std::filesystem::path& data_dir,
                  const std::vector<std::string>& restart_args, bool automatic_checks,
                  std::function<void()> quit, common::Logger& logger);
    ~UpdateService();

    UpdateService(const UpdateService&) = delete;
    UpdateService& operator=(const UpdateService&) = delete;

    /// UI 側の経路を包み、更新のコマンドを受け持つ経路を返す。同時に包めるのは 1 本だけ。
    /// @param ui UI 側の経路。戻り値より長く生存させる
    /// @return 包んだ経路。中継か UiBridge の UI 側に使う。このオブジェクトより先に破棄する
    [[nodiscard]] std::unique_ptr<control_protocol::MessageChannel> attach(
        control_protocol::MessageChannel& ui);

    /// エンジンとの接続が切れた（親機モード）。適用の可否の判断を、つなぎ直すまで止める。
    void on_engine_detached() noexcept;

private:
    class Attachment;
    class TickTimer;

    common::SteadyClock clock_;
    win::Win32UpdaterLauncher launcher_;
    bool automatic_checks_;
    std::function<void()> quit_;
    // 包んでいる経路の受け持ち。attach() の戻り値が破棄されると nullptr に戻る。
    UpdateGate* gate_ = nullptr;
    std::unique_ptr<TickTimer> timer_;
};

}  // namespace vocroz::pa_desktop
