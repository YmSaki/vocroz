// SPDX-License-Identifier: AGPL-3.0-only
//
// composition_root.h の実装。

#include "composition_root.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <juce_gui_basics/juce_gui_basics.h>

#include "vocroz/client/client_app.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/ipc/factories.h"
#include "vocroz/persistence/crash_dump_handler.h"
#include "vocroz/persistence/factories.h"
#include "vocroz/webui/ui_assets.h"

#include "app_config.h"
#include "app_constants.h"
#include "diagnostics_service.h"
#include "dialog_text.h"
#include "host_mode.h"
#include "instance_forwarding.h"
#include "update_service.h"
#include "win/known_paths.h"
#include "win/win32_dialogs.h"
#include "win/win32_single_instance.h"

namespace vocroz::pa_desktop {

// CMake の vocroz_embed_ui_assets()（apps/pa-desktop/CMakeLists.txt）が生成する関数。
webui::UiAssetTable embedded_ui_assets();

namespace {

// データフォルダは絶対パスにそろえる。pa-engine のパイプの名前はパスから作るので、
// 起動のたびに表記が違っても同じエンジンを指すように。
[[nodiscard]] std::optional<std::filesystem::path> resolve_data_dir(
    const std::optional<std::string>& option) {
    const auto base =
        option ? std::optional{std::filesystem::path{std::u8string(option->begin(), option->end())}}
               : win::default_data_dir();
    if (!base) {
        return std::nullopt;
    }
    std::error_code error;
    auto absolute = std::filesystem::absolute(*base, error);
    if (error) {
        return std::nullopt;
    }
    std::filesystem::create_directories(absolute, error);
    if (error) {
        return std::nullopt;
    }
    return absolute;
}

void quit_message_loop() {
    juce::MessageManager::getInstance()->stopDispatchLoop();
}

// 2 つ目の起動はログを残さない。既存のインスタンスと同じログファイルを同時に開いて、
// ローテーションを乱さないため（受け渡しの結果は既存のインスタンスのログに残る）。
class DiscardLogger final : public common::Logger {
public:
    void log(common::LogLevel /*level*/, std::string_view /*message*/) noexcept override {}
};

// 同じ範囲のインスタンスがすでに動いているときの 2 つ目の起動。引数を渡し、画面を作らずに終わる
// （docs/adr/0007-launch-interface.md、docs/adr/0048-single-instance-forwarding.md）。
[[nodiscard]] int forward_to_existing(const win::Win32SingleInstance& instance,
                                      const LaunchOptions& options) {
    DiscardLogger logger;
    win::allow_existing_instance_to_come_forward();
    auto channel = ipc::connect_pipe_client(instance.pipe_name(), kForwardConnectTimeout, logger);
    if (!channel) {
        return kExitFatal;
    }
    ForwardSender sender{*channel.value()};
    if (!sender.send(forward_request_from(options))) {
        return kExitFatal;
    }
    return sender.wait(kForwardReplyTimeout) == ForwardOutcome::kAccepted ? kExitForwarded
                                                                          : kExitFatal;
}

// 2 つ目の起動から渡された要求の行き先。パイプの受信スレッドからメッセージスレッドへ移した
// 処理が、モードを片付けた後に動かないよう、weak_ptr で参照する。
struct ForwardTargets {
    client::ClientApp* client = nullptr;
    HostMode* host = nullptr;
};

void apply_forward_request(ForwardTargets& targets, const ForwardRequest& request) {
    if (targets.client != nullptr) {
        if (request.join) {
            targets.client->show_invite(*request.join);
        }
        targets.client->bring_to_front();
    } else if (targets.host != nullptr) {
        // 親機モードの 2 回目の起動は前面に出すだけ（招待を持つ起動は子機モードになる）。
        targets.host->bring_to_front();
    }
}

/// 2 つの包みを重ねた経路。外側（outer）が内側（inner）を包み、外側から先に破棄する。
/// 子機モードは包んだ経路を 1 つだけ受け取るので、更新と診断レポートの包みをまとめて渡す。
class StackedChannel final : public control_protocol::MessageChannel {
public:
    StackedChannel(std::unique_ptr<control_protocol::MessageChannel> inner,
                   std::unique_ptr<control_protocol::MessageChannel> outer)
        : inner_(std::move(inner)), outer_(std::move(outer)) {}
    ~StackedChannel() override {
        outer_.reset();
        inner_.reset();
    }
    StackedChannel(const StackedChannel&) = delete;
    StackedChannel& operator=(const StackedChannel&) = delete;

    common::Result<void, control_protocol::ChannelError> send(std::string_view message) override {
        return outer_->send(message);
    }
    void set_listener(control_protocol::MessageListener* listener) override {
        outer_->set_listener(listener);
    }

private:
    std::unique_ptr<control_protocol::MessageChannel> inner_;
    std::unique_ptr<control_protocol::MessageChannel> outer_;
};

}  // namespace

CompositionRoot::CompositionRoot(LaunchOptions options) : options_(std::move(options)) {}

int CompositionRoot::run() {
    const DialogLanguage language =
        options_.lang ? dialog_language_from_tag(*options_.lang) : win::os_dialog_language();
    const auto data_dir = resolve_data_dir(options_.data_dir);
    if (!data_dir) {
        // ログの置き場所もないので、ダイアログだけで知らせる。
        win::show_error(startup_failed_text(language));
        return kExitFatal;
    }
    const bool client = options_.mode == Mode::kClient;
    // 単一インスタンスの範囲（ユーザー × データフォルダ × モード）を決められなければ、
    // これまでどおり起動する。起動できないより、2 つ目のウィンドウが開くほうが害が小さいため。
    auto instance = win::Win32SingleInstance::acquire(*data_dir, options_.mode);
    if (instance && !instance->first()) {
        return forward_to_existing(*instance, options_);
    }
    auto logger = persistence::make_rotating_file_logger(
        persistence::LogOptions{.directory = persistence::log_directory(*data_dir),
                                .base_name = client ? kClientLogBaseName : kHostLogBaseName,
                                .min_level = options_.log_level});
    // 子機は音声のキャプチャと送信もこのプロセスで行うので、異常終了の原因を追えるようダンプを残す。
    // JUCE やモードの組み立てでスレッドを始める前に入れる。ファイル名はログと同じくモードで分け、
    // 同じデータフォルダで親機モードと子機モードが動いても、どちらが落ちたかを見分けられるようにする。
    persistence::install_minidump_crash_handler(persistence::crash_dump_directory(*data_dir),
                                                client ? kClientLogBaseName : kHostLogBaseName,
                                                *logger);

    // JUCE の初期化はモードの組み立てより先に行い、組み立てたものを破棄した後に終える。
    const juce::ScopedJuceInitialiser_GUI juce_scope;

    // 2 つ目の起動からの引数の待ち受け。画面を作る前に始め、2 つ目がつながるまでの時間を短くする。
    // 届いた要求はメッセージループが回り始めてから画面に渡す。
    auto targets = std::make_shared<ForwardTargets>();
    std::unique_ptr<control_protocol::MessageChannel> forward_channel;
    std::unique_ptr<ForwardReceiver> forward_receiver;
    if (instance) {
        if (auto server = ipc::make_pipe_server(instance->pipe_name(), *logger)) {
            forward_channel = std::move(server).value();
            forward_receiver = std::make_unique<ForwardReceiver>(
                *forward_channel, *logger,
                [weak = std::weak_ptr<ForwardTargets>{targets}](ForwardRequest request) {
                    juce::MessageManager::callAsync([weak, request = std::move(request)] {
                        if (const auto alive = weak.lock()) {
                            apply_forward_request(*alive, request);
                        }
                    });
                });
        } else {
            logger->log(
                common::LogLevel::kWarning,
                "2 つ目の起動から引数を受け取るパイプを作れません。2 つ目の起動は失敗します");
        }
    } else {
        logger->log(common::LogLevel::kWarning,
                    "単一インスタンスの範囲を決められないため、二重起動を防げません");
    }

    // 更新の確認と適用は親機モードと子機モードで共通に受け持つ（docs/adr/0013-installer-and-updater.md）。
    // モードより先に作り、後に破棄する。pa-updater は remote-pa と同じフォルダにある。
    std::unique_ptr<UpdateService> updates;
    if (const auto directory = win::executable_directory()) {
        updates = std::make_unique<UpdateService>(
            *directory / L"pa-updater.exe", *data_dir, restart_arguments(options_),
            options_.update_check, quit_message_loop, *logger);
    } else {
        logger->log(common::LogLevel::kWarning,
                    "pa-updater の場所を決められないため、更新を確認できません");
    }
    // 診断レポートの作成も両方のモードで受け持つ。エンジンが止まっても作れるよう、pa-engine では
    // なくこのプロセスで作る（docs/adr/0061-diagnostic-report-from-ui.md）。更新の包みの外側に置く。
    auto diagnostics =
        std::make_unique<DiagnosticsService>(*data_dir, client ? "子機" : "親機", *logger);
    const auto wrap_ui_channel = [&updates, &diagnostics](control_protocol::MessageChannel& ui)
        -> std::unique_ptr<control_protocol::MessageChannel> {
        auto inner = updates ? updates->attach(ui) : nullptr;
        auto outer = diagnostics->attach(inner ? *inner : ui);
        if (!inner) {
            return outer;
        }
        return std::make_unique<StackedChannel>(std::move(inner), std::move(outer));
    };

    std::unique_ptr<client::ClientApp> client_app;
    std::unique_ptr<HostMode> host_mode;
    if (client) {
        auto app = client::make_client_app(
            client::ClientAppConfig{
                .data_dir = *data_dir,
                .lang = options_.lang,
                .join = options_.join,
                .ui_assets = embedded_ui_assets(),
                .rendezvous_url = options_.rendezvous_url.value_or(kDefaultRendezvousUrl),
                .confirm_leave = [language] { return win::confirm(client_close_text(language)); },
                .quit = quit_message_loop,
                .wrap_ui_channel = wrap_ui_channel},
            *logger);
        if (!app) {
            win::show_error(startup_failed_text(language));
            return kExitFatal;
        }
        client_app = std::move(app).value();
        targets->client = client_app.get();
    } else {
        auto host = HostMode::create(HostModeConfig{.data_dir = *data_dir,
                                                    .options = options_,
                                                    .language = language,
                                                    .ui_assets = embedded_ui_assets(),
                                                    .quit = quit_message_loop,
                                                    .updates = updates.get(),
                                                    .diagnostics = diagnostics.get()},
                                     *logger);
        if (!host) {
            win::show_error(startup_failed_text(language));
            return kExitFatal;
        }
        host_mode = std::move(host).value();
        targets->host = host_mode.get();
    }

    juce::MessageManager::getInstance()->runDispatchLoop();

    // メッセージループを抜けたら、待ち受けを止めてから、画面とキャプチャを JUCE の終了より先に
    // 片付ける。targets
    // を先に手放し、まだ実行されていない受け渡しが片付けたモードに触れないようにする。
    forward_receiver.reset();
    forward_channel.reset();
    targets.reset();
    client_app.reset();
    host_mode.reset();
    diagnostics.reset();
    updates.reset();
    logger->log(common::LogLevel::kInfo, "remote-pa を終了しました");
    return kExitOk;
}

}  // namespace vocroz::pa_desktop
