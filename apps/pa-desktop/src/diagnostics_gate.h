// SPDX-License-Identifier: AGPL-3.0-only
//
// 診断レポートの作成（entity "diagnostics"）を UI とやり取りする MessageChannel
// （docs/adr/0061-diagnostic-report-from-ui.md）。
//
// 正本は pa-engine ではなく remote-pa が持つ。エンジンが止まったりハングしたりしたときこそ
// レポートが要り、子機モードには pa-engine がないため。更新の受け持ち（UpdateGate）と同じく、
// UI 側の経路を包む。
// - UI からの create_diagnostic_report はここで受け、Ack か Reject を返し、奥へは渡さない。
//   受け付けたら、作る処理を作成用のスレッドへ渡す（メッセージスレッドと音声のスレッドを
//   止めないため）。それ以外のメッセージはそのまま奥へ渡す。
// - 奥から UI へのメッセージはそのまま渡し、途中で接続とデバイスの状態を読む。レポートには
//   状態の正規名と数だけを書き、名前（セッション名、デバイス名）は書かない。
// - 作り終えたら diagnostics_updated と通知（notice）で UI に知らせる。
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/events.h"
#include "vocroz/control_protocol/listener_slot.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"

namespace vocroz::pa_desktop {

/// 診断レポートの entity の ID。UI はこの entity にだけ create_diagnostic_report を送る。
inline constexpr std::string_view kDiagnosticsEntityId = "diagnostics";

/// DiagnosticsGate が使う処理。
struct DiagnosticsGateHooks {
    /// 作成用のスレッドで呼ぶ、レポートを作る処理。作ったら置いた場所をエクスプローラーで開く。
    /// 引数は、UI に届いた状態から集めた接続とデバイスの説明（1 要素が 1 行）。
    /// 作ったファイルのパスを返す。作れなければ std::nullopt。
    std::function<std::optional<std::filesystem::path>(const std::vector<std::string>&)>
        make_report;
    /// 処理を作成用のスレッドで実行する。前に渡した処理が終わってから次を渡す。
    std::function<void(std::function<void()>)> run_in_background;
};

/// 診断レポートの作成を受け持つ、UI 側の経路の包み。
/// スレッド安全性:
/// - UI の経路の受信と tick() は JUCE のメッセージスレッドから呼ぶ。
/// - send()、set_listener()、on_engine_detached() はオーディオスレッド以外のどのスレッドからも
///   呼び出し可能（親機モードでは、パイプの受信スレッドが send() を呼ぶ）。
/// - hooks の make_report は run_in_background が実行するスレッドで呼ばれる。
class DiagnosticsGate final : public control_protocol::MessageChannel {
public:
    /// @param ui UI 側の経路。このオブジェクトより長く生存させる
    /// @param hooks 作る処理と、作成用のスレッドでの実行。渡した処理はこのオブジェクトの破棄より
    ///              前に終わらせる
    DiagnosticsGate(control_protocol::MessageChannel& ui, DiagnosticsGateHooks hooks);
    /// UI の経路のリスナーを外す。
    ~DiagnosticsGate() override;

    DiagnosticsGate(const DiagnosticsGate&) = delete;
    DiagnosticsGate& operator=(const DiagnosticsGate&) = delete;

    /// 奥（エンジンか子機ロジック）から UI へ送る。接続とデバイスの状態を読んでから、そのまま渡す。
    [[nodiscard]] common::Result<void, control_protocol::ChannelError> send(
        std::string_view message) override;
    /// UI からのメッセージ（診断レポートのコマンドを除く）の受け取り手を設定する。
    void set_listener(control_protocol::MessageListener* listener) override;

    /// 定期的に（1 秒ほどの間隔で）呼ぶ。作り終えたレポートを UI に知らせる。
    void tick();

    /// エンジンとの接続が切れた（親機モード）。レポートにエンジンとつながっていないことを書く。
    void on_engine_detached();

private:
    /// UI の経路の受信を受け、診断レポートのコマンドを取り出す。
    class Observer final : public control_protocol::MessageListener {
    public:
        explicit Observer(DiagnosticsGate& owner) noexcept : owner_(owner) {}
        void on_message(std::string_view message) override;
        void on_closed() override;

    private:
        DiagnosticsGate& owner_;
    };

    /// UI に届いた状態のうち、レポートに書くもの。名前は持たない。
    struct Observed {
        /// 親機モードのスナップショットを受けたか、子機モードのスナップショットを受けたか。
        enum class Mode { kUnknown, kHost, kClient };
        Mode mode = Mode::kUnknown;
        bool engine_detached = false;
        control_protocol::SessionState session_state = control_protocol::SessionState::kIdle;
        control_protocol::OutputDeviceState output_state =
            control_protocol::OutputDeviceState::kNone;
        std::size_t output_devices = 0;
        std::size_t midi_devices = 0;
        std::size_t channels = 0;
        control_protocol::ClientState client_state = control_protocol::ClientState::kDisconnected;
        std::size_t input_devices = 0;
        bool input_selected = false;
        bool input_missing = false;
        bool output_selected = false;
        bool output_missing = false;
        unsigned input_channels = 1;
    };

    void on_ui_message(std::string_view message);
    void handle_command(const control_protocol::DiscreteCommand& command);
    void observe(std::string_view message) noexcept;
    void publish();
    void send_to_ui(const control_protocol::EngineToUiMessage& message);
    [[nodiscard]] std::vector<std::string> describe_observed() const;

    control_protocol::MessageChannel& ui_;
    DiagnosticsGateHooks hooks_;
    Observer observer_;
    control_protocol::MessageListenerSlot listener_;
    // メッセージスレッドだけが触る。
    control_protocol::Revision revision_ = 0;
    bool creating_ = false;
    // 作成用のスレッドが書き、tick() が受け取る結果。外側の optional は「作り終えたか」。
    mutable std::mutex mutex_;
    std::optional<std::optional<std::filesystem::path>> finished_;
    Observed observed_;
};

}  // namespace vocroz::pa_desktop
