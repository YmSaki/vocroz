// SPDX-License-Identifier: AGPL-3.0-only
//
// MIDI デバイスのキューの開閉の通知（JUCE のメッセージスレッド）を、コントロールスレッドへ移して
// ミキサーのグラフに反映する（docs/adr/0039-pa-engine-juce-message-thread.md）。
// EngineMixer はコントロールスレッドからだけ使う約束なので、メッセージスレッドからは直接呼ばない。
// 使える MIDI 入力ポートの一覧の変化も同じようにコントロールスレッドへ移して知らせ、
// オペレーターの Panic に備えて開いているキューを覚えておく
// （docs/adr/0056-instrument-and-midi-routing.md）。
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "control_loop.h"
#include "device_midi_inputs.h"
#include "engine_mixer.h"

namespace vocroz::engine {

/// MIDI デバイスの開閉をグラフの MIDI ソースに反映する。
/// スレッド安全性: DeviceMidiListener の関数はメッセージスレッドから呼ばれ、ミキサーの操作は
/// コントロールスレッドで行う。
class DeviceMidiRelay final : public DeviceMidiListener {
public:
    /// 使える MIDI 入力ポートの一覧を受け取る関数。コントロールスレッドで呼ばれる。
    using ListHandler = std::function<void(std::vector<audio_core::MidiDeviceInfo>)>;

    /// @param loop    コントロールスレッドのループ。このオブジェクトより長く生存させる
    /// @param mixer   MIDI ソースをつなぐミキサー。このオブジェクトより長く生存させる
    /// @param on_list 一覧の受け取り先。空なら一覧を捨てる
    DeviceMidiRelay(ControlLoop& loop, EngineMixer& mixer, ListHandler on_list = {})
        : loop_(loop), mixer_(mixer), on_list_(std::move(on_list)) {}

    void on_midi_device_opened(const std::string& device_id,
                               std::shared_ptr<audio_core::MidiInputQueue> queue) override;
    void on_midi_device_closed(const std::string& device_id) override;
    void on_midi_devices_listed(std::vector<audio_core::MidiDeviceInfo> devices) override;

    /// グラフにつないだ MIDI デバイスのキューすべてに Panic を求める。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    void panic_all();

private:
    ControlLoop& loop_;
    EngineMixer& mixer_;
    ListHandler on_list_;
    // グラフにつないだキュー。コントロールスレッドだけが触る。
    std::map<std::string, std::shared_ptr<audio_core::MidiInputQueue>, std::less<>> queues_;
};

}  // namespace vocroz::engine
