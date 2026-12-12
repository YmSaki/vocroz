// SPDX-License-Identifier: AGPL-3.0-only
//
// update_service.h の実装。

#include "update_service.h"

#include <utility>

#include <juce_events/juce_events.h>

namespace vocroz::pa_desktop {
namespace {

/// 確認の終わりと自動の確認の時刻を見回る間隔。確認には数秒以上かかるので、1 秒の遅れは
/// 目立たない。短くしすぎてメッセージスレッドを無駄に起こさないため。
constexpr int kTickIntervalMs = 1000;

}  // namespace

/// UpdateGate を持ち、破棄されたら UpdateService から外れる経路。
class UpdateService::Attachment final : public control_protocol::MessageChannel {
public:
    Attachment(UpdateService& service, control_protocol::MessageChannel& ui)
        : service_(service),
          gate_(ui, service.launcher_, service.clock_, service.automatic_checks_, [&service] {
              if (service.quit_) {
                  service.quit_();
              }
          }) {
        service_.gate_ = &gate_;
        // 起動時の確認を、最初の見回りを待たずに始める。
        gate_.tick();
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
    UpdateService& service_;
    UpdateGate gate_;
};

/// UpdateGate::tick() を一定の間隔で呼ぶ JUCE のタイマー（コールバックはメッセージスレッド）。
class UpdateService::TickTimer final : public juce::Timer {
public:
    explicit TickTimer(UpdateService& service) : service_(service) {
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
    UpdateService& service_;
};

UpdateService::UpdateService(std::filesystem::path updater_executable,
                             const std::filesystem::path& data_dir,
                             const std::vector<std::string>& restart_args, bool automatic_checks,
                             std::function<void()> quit, common::Logger& logger)
    : launcher_(std::move(updater_executable), data_dir, restart_args, logger),
      automatic_checks_(automatic_checks),
      quit_(std::move(quit)),
      timer_(std::make_unique<TickTimer>(*this)) {}

UpdateService::~UpdateService() {
    timer_.reset();
}

std::unique_ptr<control_protocol::MessageChannel> UpdateService::attach(
    control_protocol::MessageChannel& ui) {
    return std::make_unique<Attachment>(*this, ui);
}

void UpdateService::on_engine_detached() noexcept {
    if (gate_ != nullptr) {
        gate_->on_engine_detached();
    }
}

}  // namespace vocroz::pa_desktop
