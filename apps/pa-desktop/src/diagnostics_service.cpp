// SPDX-License-Identifier: AGPL-3.0-only
//
// diagnostics_service.h の実装。

#include "diagnostics_service.h"

#include <chrono>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

#include <juce_events/juce_events.h>

#include "vocroz/common/version_info.h"
#include "vocroz/persistence/diagnostic_report.h"
#include "vocroz/persistence/factories.h"

#include "win/win32_file_reveal.h"
#include "win/win32_system_info.h"

namespace vocroz::pa_desktop {
namespace {

/// 作り終えたレポートを見回る間隔。作成は 1 秒前後かかるので、1 秒の遅れは目立たない。
constexpr int kTickIntervalMs = 1000;

/// 作成用のスレッド。同時に 1 つの処理だけを実行する
/// （DiagnosticsGate が作成中は受け付けないため）。
/// 次の処理を渡すときと破棄のときに、前の処理の終わりを待つ。
class BackgroundRunner {
public:
    BackgroundRunner() = default;
    ~BackgroundRunner() {
        join();
    }
    BackgroundRunner(const BackgroundRunner&) = delete;
    BackgroundRunner& operator=(const BackgroundRunner&) = delete;

    void run(std::function<void()> job) {
        join();
        thread_ = std::thread{std::move(job)};
    }

private:
    void join() {
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    std::thread thread_;
};

}  // namespace

/// DiagnosticsGate と作成用のスレッドを持ち、破棄されたら DiagnosticsService から外れる経路。
class DiagnosticsService::Attachment final : public control_protocol::MessageChannel {
public:
    Attachment(DiagnosticsService& service, control_protocol::MessageChannel& ui)
        : service_(service),
          gate_(ui, DiagnosticsGateHooks{
                        .make_report =
                            [&service](const std::vector<std::string>& lines) {
                                return service.make_report(lines);
                            },
                        .run_in_background =
                            [this](std::function<void()> job) { runner_.run(std::move(job)); }}) {
        service_.gate_ = &gate_;
    }
    ~Attachment() override {
        service_.gate_ = nullptr;
    }
    Attachment(const Attachment&) = delete;
    Attachment& operator=(const Attachment&) = delete;

    common::Result<void, control_protocol::ChannelError> send(std::string_view message) override {
        return gate_.send(message);
    }
    void set_listener(control_protocol::MessageListener* listener) override {
        gate_.set_listener(listener);
    }

private:
    DiagnosticsService& service_;
    DiagnosticsGate gate_;
    // 作成中の処理は gate_ に結果を書くので、gate_ より後に宣言し、先に破棄して（待って）おく。
    BackgroundRunner runner_;
};

/// DiagnosticsGate::tick() を一定の間隔で呼ぶ JUCE のタイマー（コールバックはメッセージスレッド）。
class DiagnosticsService::TickTimer final : public juce::Timer {
public:
    explicit TickTimer(DiagnosticsService& service) : service_(service) {
        startTimer(kTickIntervalMs);
    }
    ~TickTimer() override {
        stopTimer();
    }
    TickTimer(const TickTimer&) = delete;
    TickTimer& operator=(const TickTimer&) = delete;

    void timerCallback() override {
        if (service_.gate_ != nullptr) {
            service_.gate_->tick();
        }
    }

private:
    DiagnosticsService& service_;
};

DiagnosticsService::DiagnosticsService(std::filesystem::path data_dir, std::string mode_label,
                                       common::Logger& logger)
    : data_dir_(std::move(data_dir)),
      mode_label_(std::move(mode_label)),
      logger_(logger),
      timer_(std::make_unique<TickTimer>(*this)) {}

DiagnosticsService::~DiagnosticsService() {
    timer_.reset();
}

std::unique_ptr<control_protocol::MessageChannel> DiagnosticsService::attach(
    control_protocol::MessageChannel& ui) {
    return std::make_unique<Attachment>(*this, ui);
}

void DiagnosticsService::on_engine_detached() {
    if (gate_ != nullptr) {
        gate_->on_engine_detached();
    }
}

std::optional<std::filesystem::path> DiagnosticsService::make_report(
    const std::vector<std::string>& session_lines) const {
    persistence::DiagnosticReportInput input;
    input.created_at = std::chrono::system_clock::now();
    input.product_version = common::version_line("remote-pa");
    input.environment.push_back("モード: " + mode_label_);
    for (auto& line : win::describe_system()) {
        input.environment.push_back(std::move(line));
    }
    input.environment.insert(input.environment.end(), session_lines.begin(), session_lines.end());
    input.data_dir = data_dir_;
    input.log_dir = persistence::log_directory(data_dir_);
    input.crash_dir = persistence::crash_dump_directory(data_dir_);
    const auto created = persistence::create_diagnostic_report(
        input, persistence::diagnostic_report_directory(data_dir_));
    if (!created) {
        logger_.log(common::LogLevel::kWarning, "診断レポートを書けませんでした");
        return std::nullopt;
    }
    logger_.log(common::LogLevel::kInfo, "診断レポートを作りました");
    if (!win::reveal_in_explorer(created.value())) {
        // レポートはできているので失敗にはしない。置き場所は利用者がデータフォルダから開ける。
        logger_.log(common::LogLevel::kWarning, "診断レポートのフォルダを開けませんでした");
    }
    return created.value();
}

}  // namespace vocroz::pa_desktop
