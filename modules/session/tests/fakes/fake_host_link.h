// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の HostLink。接続の要求と、送った制御メッセージを記録する。
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/session/ports/host_link.h"

namespace vocroz::session {

/// 子機側の接続の操作を記録する HostLink。
class FakeHostLink final : public HostLink {
public:
    void connect(const HostEndpoint& endpoint) override {
        connected_to_ = endpoint;
        open_ = true;
    }

    void reconnect() override {
        ++reconnect_count_;
    }

    void send(std::span<const std::uint8_t> message) override {
        sent_.emplace_back(message.begin(), message.end());
    }

    bool send_midi(std::span<const std::uint8_t> message) override {
        if (failing_midi_) {
            return false;
        }
        sent_midi_.emplace_back(message.begin(), message.end());
        return true;
    }

    void apply_return_mute(bool muted, std::uint32_t epoch) override {
        return_mute_ = ReturnMute{muted, epoch};
    }
    void close() override {
        open_ = false;
        ++close_count_;
    }

    /// apply_return_mute() で渡された値。
    struct ReturnMute {
        bool muted = true;
        std::uint32_t epoch = 0;
    };
    /// 最後に apply_return_mute() で渡された値。
    [[nodiscard]] const std::optional<ReturnMute>& return_mute() const noexcept {
        return return_mute_;
    }
    /// 最後に connect() した接続先。
    [[nodiscard]] const std::optional<HostEndpoint>& connected_to() const noexcept {
        return connected_to_;
    }

    /// connect() の後、close() されていなければ true。
    [[nodiscard]] bool open() const noexcept {
        return open_;
    }

    [[nodiscard]] int reconnect_count() const noexcept {
        return reconnect_count_;
    }

    [[nodiscard]] int close_count() const noexcept {
        return close_count_;
    }

    /// 送ったメッセージ（送った順）。
    [[nodiscard]] const std::vector<std::vector<std::uint8_t>>& sent() const noexcept {
        return sent_;
    }

    void clear_sent() noexcept {
        sent_.clear();
    }

    /// MIDI レーンで送ったメッセージ（送った順）。
    [[nodiscard]] const std::vector<std::vector<std::uint8_t>>& sent_midi() const noexcept {
        return sent_midi_;
    }

    void clear_sent_midi() noexcept {
        sent_midi_.clear();
    }

    /// true なら以後の send_midi() を失敗させる（接続がない、送信待ちが満杯の再現）。
    void fail_midi(bool failing) noexcept {
        failing_midi_ = failing;
    }

private:
    std::optional<HostEndpoint> connected_to_;
    bool open_ = false;
    int reconnect_count_ = 0;
    int close_count_ = 0;
    std::vector<std::vector<std::uint8_t>> sent_;
    std::vector<std::vector<std::uint8_t>> sent_midi_;
    bool failing_midi_ = false;
    std::optional<ReturnMute> return_mute_;
};

}  // namespace vocroz::session
