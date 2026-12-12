// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の
// MidiSendControl。登録したデバイスだけを開け、開いているデバイスと送信ミュートを記録する。
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vocroz/session/ports/midi_send_control.h"

namespace vocroz::session {

/// 登録したデバイスの一覧を返し、その中のデバイスだけを開く MidiSendControl。
class FakeMidiSendControl final : public MidiSendControl {
public:
    std::vector<control_protocol::MidiDevice> list_midi_inputs() override {
        return devices_;
    }

    bool open_midi_input(const std::string& device_id) override {
        close_midi_input();
        ++open_count_;
        const bool listed = std::any_of(devices_.begin(), devices_.end(),
                                        [&](const auto& d) { return d.id == device_id; });
        if (!listed || failing_) {
            return false;
        }
        opened_ = device_id;
        return true;
    }

    void close_midi_input() override {
        if (opened_) {
            ++close_count_;
        }
        opened_.reset();
    }

    void set_midi_send_muted(bool muted) override {
        muted_ = muted;
    }

    /// 使えるデバイスを追加する。
    void add(std::string id, std::string name) {
        devices_.push_back(control_protocol::MidiDevice{std::move(id), std::move(name)});
    }

    /// デバイスを一覧から消す（抜去の再現）。開いていても閉じない。
    void remove(const std::string& id) {
        std::erase_if(devices_, [&](const auto& d) { return d.id == id; });
    }

    /// true なら以後の open_midi_input() を、デバイスがあっても失敗させる（ほかのアプリが使用中）。
    void fail_opens(bool failing) noexcept {
        failing_ = failing;
    }

    /// 開いているデバイス。
    [[nodiscard]] const std::optional<std::string>& opened() const noexcept {
        return opened_;
    }

    /// 最後に反映した送信ミュート。
    [[nodiscard]] bool muted() const noexcept {
        return muted_;
    }

    /// open_midi_input() を呼んだ回数。
    [[nodiscard]] int open_count() const noexcept {
        return open_count_;
    }

    /// 開いていたデバイスを閉じた回数。
    [[nodiscard]] int close_count() const noexcept {
        return close_count_;
    }

private:
    std::vector<control_protocol::MidiDevice> devices_;
    std::optional<std::string> opened_;
    bool muted_ = false;
    bool failing_ = false;
    int open_count_ = 0;
    int close_count_ = 0;
};

}  // namespace vocroz::session
