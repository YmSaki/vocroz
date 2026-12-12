// SPDX-License-Identifier: AGPL-3.0-only
//
// host_mode.h の実装。

#include "host_mode.h"

#include <cstdint>
#include <initializer_list>
#include <random>
#include <string>
#include <utility>

#include <juce_events/juce_events.h>

#include "vocroz/control_protocol/events.h"
#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/ipc/factories.h"
#include "vocroz/webui/factories.h"

#include "app_constants.h"
#include "win/known_paths.h"
#include "win/win32_dialogs.h"

namespace vocroz::pa_desktop {
namespace {

/// ipc の名前付きパイプのクライアントでつなぐ EngineConnector。
class PipeEngineConnector final : public EngineConnector {
public:
    PipeEngineConnector(std::wstring pipe_name, common::Logger& logger)
        : pipe_name_(std::move(pipe_name)), logger_(logger) {}

    common::Result<std::unique_ptr<control_protocol::MessageChannel>, ConnectError> connect()
        override {
        auto channel = ipc::connect_pipe_client(pipe_name_, kEngineConnectWait, logger_);
        if (channel) {
            return std::move(channel).value();
        }
        switch (channel.error()) {
            case ipc::PipeError::kNotFound:
                return common::make_unexpected(ConnectError::kNotRunning);
            case ipc::PipeError::kAlreadyExists:
            case ipc::PipeError::kAccessDenied:
            case ipc::PipeError::kUntrustedServer:
            case ipc::PipeError::kSystemError:
                return common::make_unexpected(ConnectError::kRefused);
        }
        return common::make_unexpected(ConnectError::kRefused);
    }

private:
    std::wstring pipe_name_;
    common::Logger& logger_;
};

[[nodiscard]] std::string_view failure_log(AttachFailure failure) {
    switch (failure) {
        case AttachFailure::kRefused:
            return "エンジンのパイプを使えません（ほかのユーザーのものか、なりすまし）";
        case AttachFailure::kLaunchFailed:
            return "pa-engine を起動できませんでした";
        case AttachFailure::kEngineExited:
            return "pa-engine が接続の前に終了しました";
        case AttachFailure::kTimedOut:
            return "pa-engine に時間内に接続できませんでした";
    }
    return "pa-engine に接続できませんでした";
}

/// PreviewSubscriptionGuard の request_id の接頭辞。前の remote-pa が使った request_id とエンジンの
/// 中で重ならないよう、起動ごとに 64 ビットの乱数を足す（docs/adr/0044-ui-instance-namespace.md）。
[[nodiscard]] std::string make_preview_guard_prefix() {
    std::random_device device;
    const std::uint64_t value = (std::uint64_t{device()} << 32U) | std::uint64_t{device()};
    constexpr int kHexDigits = 16;
    constexpr std::uint64_t kNibbleMask = 0xF;
    std::string hex(kHexDigits, '0');
    for (int i = 0; i < kHexDigits; ++i) {
        const auto nibble =
            static_cast<unsigned>((value >> (4U * static_cast<unsigned>(i))) & kNibbleMask);
        hex[static_cast<std::size_t>(kHexDigits - 1 - i)] = "0123456789abcdef"[nibble];
    }
    return std::string{kPreviewGuardRequestIdPrefix} + "-" + hex;
}

}  // namespace

/// 接続の手順を一定の間隔で進める JUCE のタイマー（コールバックはメッセージスレッド）。
class HostMode::AttachTimer final : public juce::Timer {
public:
    explicit AttachTimer(EngineAttacher& attacher) : attacher_(attacher) {
        startTimer(static_cast<int>(kAttachTickInterval.count()));
    }
    ~AttachTimer() override {
        stopTimer();
    }
    AttachTimer(const AttachTimer&) = delete;
    AttachTimer& operator=(const AttachTimer&) = delete;

    void timerCallback() override {
        attacher_.tick();
    }

private:
    EngineAttacher& attacher_;
};

common::Result<std::unique_ptr<HostMode>, HostModeError> HostMode::create(HostModeConfig config,
                                                                          common::Logger& logger) {
    auto pipe_name = ipc::engine_pipe_name(config.data_dir);
    if (!pipe_name) {
        logger.log(common::LogLevel::kError, "エンジンのパイプの名前を決められません");
        return common::make_unexpected(HostModeError::kPipeNameUnavailable);
    }
    const auto directory = win::executable_directory();
    if (!directory) {
        logger.log(common::LogLevel::kError, "pa-engine の場所を決められません");
        return common::make_unexpected(HostModeError::kEngineNotFound);
    }
    auto connector = std::make_unique<PipeEngineConnector>(std::move(pipe_name).value(), logger);
    auto launcher = std::make_unique<win::Win32EngineLauncher>(
        *directory / L"pa-engine.exe", config.data_dir,
        log_level_argument(config.options.log_level), logger);
    auto host = std::make_unique<HostMode>(ConstructionKey{}, std::move(config), logger,
                                           std::move(connector), std::move(launcher));
    host->open_window();
    return host;
}

HostMode::HostMode(ConstructionKey /*key*/, HostModeConfig config, common::Logger& logger,
                   std::unique_ptr<EngineConnector> connector,
                   std::unique_ptr<win::Win32EngineLauncher> launcher)
    : config_(std::move(config)),
      logger_(logger),
      connector_(std::move(connector)),
      launcher_(std::move(launcher)),
      attacher_(*connector_, *launcher_, clock_, *this),
      preview_guard_prefix_(make_preview_guard_prefix()),
      alive_(std::make_shared<HostMode*>(this)) {}

HostMode::~HostMode() {
    // 先に印を消し、メッセージスレッドに積まれた切断の処理が動かないようにする。
    alive_.reset();
    timer_.reset();
    // エンジンとの経路を外す前に映像の窓を閉じ、プレビューの購読をやめるコマンドを送っておく。
    close_sub_window(production_ui_);
    detach();
    close_sub_window(routing_ui_);
    close_sub_window(media_ui_);
    // 診断レポートと更新の受け持ちを windows_ から外してから、窓を破棄する。
    diagnostics_side_.reset();
    ui_side_.reset();
    if (web_ui_) {
        windows_.remove(web_ui_->channel());
    }
    web_ui_.reset();
}

void HostMode::bring_to_front() {
    if (web_ui_) {
        web_ui_->bring_to_front();
    }
}

void HostMode::open_window() {
    webui::WebUiHostOptions ui_options;
    ui_options.window = {.title = "VOCROZ",
                         .width = kHostWindowWidth,
                         .height = kHostWindowHeight,
                         .min_width = kHostWindowMinWidth,
                         .min_height = kHostWindowMinHeight};
    ui_options.launch = {.mode = webui::UiMode::kHost,
                         .lang = config_.options.lang,
                         .join = {},
                         .screen = webui::UiScreen::kMain,
                         .request_id_prefix = kMixerRequestIdPrefix};
    ui_options.assets = config_.ui_assets;
    ui_options.user_data_folder = config_.data_dir / kHostWebViewDataFolderName;
    ui_options.on_close_requested = [this] { on_close_requested(); };
    ui_options.on_open_routing = [this] { open_routing_window(); };
    ui_options.on_open_media = [this] { open_media_window(); };
    ui_options.on_open_production = [this] { open_production_window(); };
    // 画面はエンジンの起動を待たずに開き、起動中であることが見えるようにする。
    web_ui_ = webui::make_juce_web_ui_host(std::move(ui_options));
    windows_.add(web_ui_->channel());
    if (config_.updates != nullptr) {
        ui_side_ = config_.updates->attach(windows_);
    }
    if (config_.diagnostics != nullptr) {
        diagnostics_side_ = config_.diagnostics->attach(ui_side_ ? *ui_side_ : windows_);
    }
    attacher_.begin();
    timer_ = std::make_unique<AttachTimer>(attacher_);
}

void HostMode::open_routing_window() {
    open_sub_window(routing_ui_,
                    SubWindow{routing_window_title(config_.language), kRoutingWindowWidth,
                              kRoutingWindowHeight, kHostWindowMinWidth, kHostWindowMinHeight,
                              webui::UiScreen::kRouting, kRoutingRequestIdPrefix});
}

void HostMode::open_media_window() {
    open_sub_window(media_ui_,
                    SubWindow{media_window_title(config_.language), kMediaWindowWidth,
                              kMediaWindowHeight, kMediaWindowMinWidth, kMediaWindowMinHeight,
                              webui::UiScreen::kMedia, kMediaRequestIdPrefix});
}

void HostMode::open_production_window() {
    const bool opening = !production_ui_;
    open_sub_window(
        production_ui_,
        SubWindow{production_window_title(config_.language), kProductionWindowWidth,
                  kProductionWindowHeight, kProductionWindowMinWidth, kProductionWindowMinHeight,
                  webui::UiScreen::kProduction, kProductionRequestIdPrefix});
    // 窓のページが読み込み後に購読する。ここでは、閉じたときにやめられるよう覚えるだけにする。
    if (opening && preview_guard_) {
        preview_guard_->set_wanted(true);
    }
}

void HostMode::open_sub_window(std::unique_ptr<webui::WebUiHost>& slot, const SubWindow& window) {
    if (slot) {
        slot->bring_to_front();
        return;
    }
    webui::WebUiHostOptions ui_options;
    ui_options.window = {.title = std::string{window.title},
                         .width = window.width,
                         .height = window.height,
                         .min_width = window.min_width,
                         .min_height = window.min_height};
    ui_options.launch = {.mode = webui::UiMode::kHost,
                         .lang = config_.options.lang,
                         .join = {},
                         .screen = window.screen,
                         .request_id_prefix = window.request_id_prefix};
    ui_options.assets = config_.ui_assets;
    // ミキサーの窓と同じフォルダにして、WebView2 のブラウザープロセスを共有する。
    ui_options.user_data_folder = config_.data_dir / kHostWebViewDataFolderName;
    // 閉じるボタンの処理の中で窓を破棄しないよう、処理を抜けてから閉じる。
    ui_options.on_close_requested = [alive = std::weak_ptr<HostMode*>(alive_), slot = &slot] {
        juce::MessageManager::callAsync([alive, slot] {
            if (const auto self = alive.lock()) {
                (*self)->close_sub_window(*slot);
            }
        });
    };
    slot = webui::make_juce_web_ui_host(std::move(ui_options));
    // エンジンにつながっていれば、窓が読み込み後に送る hello でスナップショットを受け取る。
    // まだつながっていなければ、つながったときの reload() で受け取り直す。
    windows_.add(slot->channel());
}

void HostMode::close_sub_window(std::unique_ptr<webui::WebUiHost>& slot) {
    if (!slot) {
        return;
    }
    // 先にまとめから外し、パイプの受信スレッドからこの窓へ送らないようにしてから破棄する。
    windows_.remove(slot->channel());
    slot.reset();
    // 映像の窓のページは、閉じるボタン（ネイティブの枠）やハングでは購読をやめるコマンドを送れない
    // ので、ここでやめる（docs/adr/0046-video-architecture.md）。
    if (&slot == &production_ui_ && preview_guard_) {
        preview_guard_->set_wanted(false);
    }
}

void HostMode::on_engine_attached(std::unique_ptr<control_protocol::MessageChannel> channel) {
    engine_ = std::move(channel);
    tap_ = std::make_unique<SessionActivityTap>(*engine_);
    preview_guard_ = std::make_unique<PreviewSubscriptionGuard>(
        *tap_, preview_guard_prefix_ + "-" + std::to_string(++preview_guard_generation_),
        static_cast<bool>(production_ui_));
    relay_ = std::make_unique<control_protocol::ChannelRelay>(
        ui_side_channel(), *preview_guard_,
        [this](control_protocol::ChannelRelay::Side side) { on_relay_closed(side); });
    // つながる前に UI が送った hello は届いていないので、読み込み直して hello からやり直させる。
    // 再アタッチのときも、UI の表示を新しいスナップショットからやり直すために同じことをする。
    web_ui_->reload();
    for (const auto* sub : {&routing_ui_, &media_ui_, &production_ui_}) {
        if (*sub) {
            (*sub)->reload();
        }
    }
    logger_.log(common::LogLevel::kInfo, "エンジンに接続しました");
}

void HostMode::on_engine_attach_failed(AttachFailure failure) {
    logger_.log(common::LogLevel::kError, failure_log(failure));
    // 接続の手順（タイマーのコールバック）の中でダイアログを開かず、手順を抜けてから尋ねる。
    juce::MessageManager::callAsync([alive = std::weak_ptr<HostMode*>(alive_)] {
        if (const auto self = alive.lock()) {
            (*self)->ask_to_retry();
        }
    });
}

void HostMode::on_relay_closed(control_protocol::ChannelRelay::Side side) {
    // UI 側の経路は、画面を閉じるときにだけ閉じる。そのときは中継ごと破棄するので何もしない。
    if (side != control_protocol::ChannelRelay::Side::kEngine) {
        return;
    }
    // パイプの受信スレッドから呼ばれる。中継の破棄はこのスレッドでは行えない（自分の受信を
    // 止めることになる）ので、メッセージスレッドへ移す。
    juce::MessageManager::callAsync([alive = std::weak_ptr<HostMode*>(alive_)] {
        if (const auto self = alive.lock()) {
            (*self)->on_engine_lost();
        }
    });
}

void HostMode::on_engine_lost() {
    if (!relay_) {
        return;
    }
    logger_.log(common::LogLevel::kWarning, "エンジンとの接続が切れました。つなぎ直します");
    detach();
    // 開いている窓に、表示しているエンジンの状態が古くなったことを知らせる。UI は状態を捨てて
    // 停止と再接続中を表示し、コマンドを送らなくなる。つながり直したら、on_engine_attached() の
    // reload() で hello からやり直させる（docs/adr/0052-engine-lost-and-unclean-exit.md）。
    // 中継を止めた後に送るので、エンジンからの古いメッセージがこの知らせを追い越さない。
    // 送れないのは読み込み中の窓だけで、その窓は読み込み後の hello に応答がないまま待つ。
    (void)windows_.send(control_protocol::encode_engine_to_ui(control_protocol::EngineLost{}));
    attacher_.begin();
}

void HostMode::ask_to_retry() {
    if (win::ask_retry(engine_unavailable_text(config_.language))) {
        attacher_.begin();
        return;
    }
    if (config_.quit) {
        config_.quit();
    }
}

void HostMode::on_close_requested() {
    // 閉じてもエンジンは止まらないが、参加者がいるときは誤操作を防ぐため確かめる
    // （既定はキャンセル）。
    if (tap_ && tap_->session_active() && !win::confirm(host_close_text(config_.language))) {
        return;
    }
    if (config_.quit) {
        config_.quit();
    }
}

void HostMode::detach() noexcept {
    // 中継を先に止めてから、包みとパイプを破棄する。
    relay_.reset();
    preview_guard_.reset();
    tap_.reset();
    engine_.reset();
    // つなぎ直すまでセッションの状態がわからないので、更新の適用を止める。
    if (config_.updates != nullptr) {
        config_.updates->on_engine_detached();
    }
    if (config_.diagnostics != nullptr) {
        config_.diagnostics->on_engine_detached();
    }
}

control_protocol::MessageChannel& HostMode::ui_side_channel() noexcept {
    if (diagnostics_side_) {
        return *diagnostics_side_;
    }
    return ui_side_ ? *ui_side_ : windows_;
}

}  // namespace vocroz::pa_desktop
