// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機モードの組み立て（Windows で JUCE を使うビルドだけ）。
// webui の MessageChannel と ipc のクライアントを ChannelRelay でつなぎ、pa-engine へ中継する
// （AGENTS.md 5.4）。
// エンジンの起動と再アタッチは EngineAttacher の手順で行い、
// 接続が切れたら同じ手順でつなぎ直す（docs/adr/0030-remote-pa-assembly.md）。
// ルーティング画面、メディア画面、映像の画面（Production Editor）は別の窓で開き、ミキサーの窓と
// ChannelGroup でまとめてパイプを共有する（docs/adr/0038-routing-window.md、
// docs/adr/0043-recording-and-media-player.md、docs/adr/0046-video-architecture.md）。
// 映像の窓を閉じたら、プレビューの購読を PreviewSubscriptionGuard でやめる。
//
// スレッド:
// - JUCE のメッセージスレッド: 生成、破棄、接続の手順、閉じるときの確認
// - パイプの受信スレッド: エンジンから UI
// への中継（ChannelRelay）。切断はメッセージスレッドへ移して扱う
// - WebView のブリッジ: UI からエンジンへの中継（メッセージスレッド）
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/common/steady_clock.h"
#include "vocroz/control_protocol/channel_group.h"
#include "vocroz/control_protocol/channel_relay.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/webui/ui_assets.h"
#include "vocroz/webui/web_ui_host.h"

#include "diagnostics_service.h"
#include "dialog_text.h"
#include "engine_attacher.h"
#include "engine_connector.h"
#include "launch_options.h"
#include "preview_subscription_guard.h"
#include "session_activity_tap.h"
#include "update_service.h"
#include "win/win32_engine_launcher.h"

namespace vocroz::pa_desktop {

/// 親機モードの起動の設定。
struct HostModeConfig {
    std::filesystem::path data_dir;  ///< データフォルダ（絶対パスで、作成済み）
    LaunchOptions options;           ///< 起動オプション（lang と log_level を使う）
    DialogLanguage language = DialogLanguage::kEnglish;  ///< ダイアログの言語
    webui::UiAssetTable ui_assets;                       ///< 埋め込んだ UI
    std::function<void()> quit;  ///< アプリを終える（メッセージループを止める）
    /// 更新の確認と適用。窓の経路を包んでエンジンとの中継の手前に置く。HostMode より長く
    /// 生存させる。nullptr なら包まない
    UpdateService* updates = nullptr;
    /// 診断レポートの作成。更新の受け持ちで包んだ経路をさらに包む。HostMode より長く生存させる。
    /// nullptr なら包まない（docs/adr/0061-diagnostic-report-from-ui.md）
    DiagnosticsService* diagnostics = nullptr;
};

/// 起動できなかった原因。
enum class HostModeError {
    kPipeNameUnavailable,  ///< パイプの名前を決められない（ログイン中のユーザーを取得できない）
    kEngineNotFound,       ///< pa-engine の場所を決められない
};

/// 実行中の親機モード。
/// スレッド安全性: メッセージスレッドで作り、同じスレッドで破棄する。
class HostMode final : public EngineAttachListener {
public:
    /// 画面を開き、エンジンへの接続の手順を始める。
    /// @param config 起動の設定
    /// @param logger ログの出力先。戻り値より長く生存させる
    /// @return 実行中の親機モード。起動できなければその原因
    [[nodiscard]] static common::Result<std::unique_ptr<HostMode>, HostModeError> create(
        HostModeConfig config, common::Logger& logger);

    /// create() だけが作れるようにする鍵（std::make_unique から使うため公開する）。
    class ConstructionKey {
        friend class HostMode;
        ConstructionKey() = default;
    };

    HostMode(ConstructionKey key, HostModeConfig config, common::Logger& logger,
             std::unique_ptr<EngineConnector> connector,
             std::unique_ptr<win::Win32EngineLauncher> launcher);
    ~HostMode() override;

    HostMode(const HostMode&) = delete;
    HostMode& operator=(const HostMode&) = delete;

    /// ミキサーの窓を最小化から戻し、前面に出す。親機モードの 2 回目の起動で使う
    /// （docs/adr/0048-single-instance-forwarding.md）。
    void bring_to_front();

    // --- EngineAttachListener ---
    void on_engine_attached(std::unique_ptr<control_protocol::MessageChannel> channel) override;
    void on_engine_attach_failed(AttachFailure failure) override;

private:
    class AttachTimer;

    void open_window();
    // ルーティング、メディア、映像の窓の設定。どれも同じ手順で開き、閉じる。
    struct SubWindow {
        std::string_view title;
        int width;
        int height;
        int min_width;
        int min_height;
        webui::UiScreen screen;
        const char* request_id_prefix;
    };

    void open_routing_window();
    void open_media_window();
    void open_production_window();
    void open_sub_window(std::unique_ptr<webui::WebUiHost>& slot, const SubWindow& window);
    void close_sub_window(std::unique_ptr<webui::WebUiHost>& slot);
    void on_relay_closed(control_protocol::ChannelRelay::Side side);
    void on_engine_lost();
    void ask_to_retry();
    void on_close_requested();
    void detach() noexcept;
    /// 中継の UI 側に使う経路（いちばん外側の包み）。
    [[nodiscard]] control_protocol::MessageChannel& ui_side_channel() noexcept;

    HostModeConfig config_;
    common::Logger& logger_;
    common::SteadyClock clock_;
    std::unique_ptr<EngineConnector> connector_;
    std::unique_ptr<win::Win32EngineLauncher> launcher_;
    EngineAttacher attacher_;

    std::unique_ptr<webui::WebUiHost> web_ui_;
    // ルーティングの窓。開いている間だけある。
    std::unique_ptr<webui::WebUiHost> routing_ui_;
    // メディアの窓（docs/adr/0043-recording-and-media-player.md）。開いている間だけある。
    std::unique_ptr<webui::WebUiHost> media_ui_;
    // 映像の窓（Production Editor。docs/adr/0046-video-architecture.md）。開いている間だけある。
    std::unique_ptr<webui::WebUiHost> production_ui_;
    // 開いている窓の経路をまとめたもの。窓より後に宣言し、窓より先に破棄されるようにする。
    control_protocol::ChannelGroup windows_;
    // windows_ を更新の受け持ち（UpdateGate）で包んだ経路。中継の UI 側はこちらを使う。
    // windows_ より後に宣言し、windows_ より先に破棄されるようにする。
    std::unique_ptr<control_protocol::MessageChannel> ui_side_;
    // ui_side_（なければ windows_）を診断レポートの受け持ち（DiagnosticsGate）で包んだ経路。
    // ある場合は中継の UI 側にこちらを使う。ui_side_ より先に破棄されるよう後に宣言する。
    std::unique_ptr<control_protocol::MessageChannel> diagnostics_side_;
    // エンジンとの経路。tap_ が engine_ を、preview_guard_ が tap_ を包み、relay_ が
    // diagnostics_side_（なければ ui_side_、それもなければ windows_）と preview_guard_ をつなぐ。
    std::unique_ptr<control_protocol::MessageChannel> engine_;
    std::unique_ptr<SessionActivityTap> tap_;
    // tap_ を包み、映像の窓を閉じたときにプレビューの購読をやめる。relay_
    // はこちらをエンジン側にする。
    std::unique_ptr<PreviewSubscriptionGuard> preview_guard_;
    // preview_guard_ が送るコマンドの request_id の接頭辞（起動ごとに乱数を足した値）。接続ごとに
    // 作り直す preview_guard_ には、接続の通し番号（preview_guard_generation_）をさらに足して渡し、
    // つなぎ直した後も同じ request_id を使わないようにする。
    std::string preview_guard_prefix_;
    std::uint64_t preview_guard_generation_ = 0;
    std::unique_ptr<control_protocol::ChannelRelay> relay_;

    std::unique_ptr<AttachTimer> timer_;
    // パイプの受信スレッドからメッセージスレッドへ移した処理が、破棄の後に動かないための印。
    std::shared_ptr<HostMode*> alive_;
};

}  // namespace vocroz::pa_desktop
