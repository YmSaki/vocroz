// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の MidiInputControl。開くよう求められたデバイスと、Panic の回数を記録する。
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "vocroz/session/ports/midi_input_control.h"

namespace vocroz::session {

/// 依頼を記録する MidiInputControl。
class FakeMidiInputControl final : public MidiInputControl {
public:
    void use_devices(std::vector<std::string> device_ids) override {
        devices_ = std::move(device_ids);
        ++selections_;
    }

    void panic_all() override {
        ++panics_;
    }

    /// @return 最後に use_devices() で求められたデバイス
    [[nodiscard]] const std::vector<std::string>& devices() const noexcept {
        return devices_;
    }

    /// @return use_devices() を呼んだ回数
    [[nodiscard]] int selections() const noexcept {
        return selections_;
    }

    /// @return panic_all() を呼んだ回数
    [[nodiscard]] int panics() const noexcept {
        return panics_;
    }

private:
    std::vector<std::string> devices_;
    int selections_ = 0;
    int panics_ = 0;
};

}  // namespace vocroz::session
