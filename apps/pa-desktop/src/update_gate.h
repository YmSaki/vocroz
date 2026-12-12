// SPDX-License-Identifier: AGPL-3.0-only
//
// 更新の確認と適用（entity "update"）を UI とやり取りする MessageChannel
// （docs/adr/0013-installer-and-updater.md）。
//
// 更新の正本は pa-engine ではなく remote-pa が持つ。pa-updater を起動するのは remote-pa で、
// 子機モードには pa-engine がないため。UI 側の経路を包み、親機モードでは pa-engine との中継の
// 手前に、子機モードでは子機ロジックの手前に置く。
// - UI からの check_update と apply_update はここで受け、Ack か Reject を返し、奥へは渡さない。
//   それ以外のメッセージはそのまま奥へ渡す。
// - 奥から UI へのメッセージはそのまま渡し、途中でセッションの状態（親機はセッションが IDLE か、
//   子機は接続しているか）を読む。適用の可否は、この読み取った状態で判断する（状態の正本は
//   エンジンか子機ロジックにあり、ここは届いたものを読むだけ）。
// - 確認の結果は update_updated と通知（notice）で UI に知らせる。
#pragma once

#include <atomic>
#include <functional>
#include <string_view>

#include "vocroz/common/ports/clock.h"
#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/events.h"
#include "vocroz/control_protocol/listener_slot.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"
#include "vocroz/update/ports/updater_launcher.h"
#include "vocroz/update/update_monitor.h"

namespace vocroz::pa_desktop {

/// 更新の entity の ID。UI はこの entity にだけ check_update と apply_update を送る。
inline constexpr std::string_view kUpdateEntityId = "update";

/// 更新の確認と適用を受け持つ、UI 側の経路の包み。
/// スレッド安全性:
/// - UI の経路の受信、tick()、on_engine_detached() は JUCE のメッセージスレッドから呼ぶ。
/// - send() と set_listener() はオーディオスレッド以外のどのスレッドからも呼び出し可能
///   （親機モードでは、パイプの受信スレッドが send() を呼ぶ）。
class UpdateGate final : public control_protocol::MessageChannel {
public:
    /// @param ui UI 側の経路。このオブジェクトより長く生存させる
    /// @param launcher pa-updater の起動。このオブジェクトより長く生存させる
    /// @param clock 時刻。このオブジェクトより長く生存させる
    /// @param automatic_checks 起動時と 24 時間ごとに自動で確認するか（--no-update-check で false）
    /// @param on_applying pa-updater --apply --restart を起動した後に呼ぶ。アプリを終える
    UpdateGate(control_protocol::MessageChannel& ui, update::ports::UpdaterLauncher& launcher,
               const common::Clock& clock, bool automatic_checks,
               std::function<void()> on_applying);
    /// UI の経路のリスナーを外す。
    ~UpdateGate() override;

    UpdateGate(const UpdateGate&) = delete;
    UpdateGate& operator=(const UpdateGate&) = delete;

    /// 奥（エンジンか子機ロジック）から UI へ送る。セッションの状態を読んでから、そのまま渡す。
    [[nodiscard]] common::Result<void, control_protocol::ChannelError> send(
        std::string_view message) override;
    /// UI からのメッセージ（更新のコマンドを除く）の受け取り手を設定する。
    void set_listener(control_protocol::MessageListener* listener) override;

    /// 定期的に（1 秒ほどの間隔で）呼ぶ。自動の確認を始め、終わった確認を UI に知らせる。
    void tick();

    /// エンジンとの接続が切れた（親機モード）。つなぎ直してスナップショットが届くまでは、
    /// セッションの状態がわからないので稼働中とみなす（フェイルセーフ）。
    void on_engine_detached() noexcept;

private:
    /// UI の経路の受信を受け、更新のコマンドを取り出す。
    class Observer final : public control_protocol::MessageListener {
    public:
        explicit Observer(UpdateGate& owner) noexcept : owner_(owner) {}
        void on_message(std::string_view message) override;
        void on_closed() override;

    private:
        UpdateGate& owner_;
    };

    void on_ui_message(std::string_view message);
    void handle_command(const control_protocol::DiscreteCommand& command);
    [[nodiscard]] common::Result<control_protocol::Revision, control_protocol::ErrorCode> apply(
        const control_protocol::DiscreteCommand& command);
    void observe(std::string_view message) noexcept;
    void report(const update::CheckReport& report);
    void publish();
    void send_to_ui(const control_protocol::EngineToUiMessage& message);
    [[nodiscard]] control_protocol::UpdateInfo info() const;

    control_protocol::MessageChannel& ui_;
    update::UpdateMonitor monitor_;
    std::function<void()> on_applying_;
    Observer observer_;
    control_protocol::MessageListenerSlot listener_;
    // 最後に届いた状態でセッションが稼働中（親機は IDLE 以外、子機は接続中）か。
    // 最初のスナップショットが届くまでは稼働中とみなす（フェイルセーフ）。
    std::atomic<bool> session_busy_{true};
};

}  // namespace vocroz::pa_desktop
