// SPDX-License-Identifier: AGPL-3.0-only
//
// ClientMidi の実装。

#include "client_midi.h"

#include <utility>

namespace vocroz::client {

ClientMidi::ClientMidi(Ports ports) : ports_(std::move(ports)) {}

ClientMidi::~ClientMidi() {
    stop_input();
}

std::vector<control_protocol::MidiDevice> ClientMidi::list_midi_inputs() {
    auto listed = ports_.catalog.list();
    if (!listed) {
        // 取れなかったときは空の一覧にする。選んでいた機器は一覧から消えたとみなされ、閉じて
        // 親機の音を止める（フェイルセーフ）。次の数え直しで戻れば開き直す。
        return {};
    }
    std::vector<control_protocol::MidiDevice> devices;
    devices.reserve(listed.value().size());
    for (auto& info : listed.value()) {
        devices.push_back(
            control_protocol::MidiDevice{.id = std::move(info.id), .name = std::move(info.name)});
    }
    return devices;
}

bool ClientMidi::open_midi_input(const std::string& device_id) {
    close_midi_input();
    auto input = ports_.open(device_id);
    if (!input) {
        return false;
    }
    lost_.store(false, std::memory_order_release);
    if (!input->start(ports_.sender, *this)) {
        // 一覧にないか、ほかのアプリが使っている。ほかのポートへは切り替えない。
        ports_.logger.log(common::LogLevel::kWarning, "client: the MIDI input could not be opened");
        return false;
    }
    input_ = std::move(input);
    ports_.logger.log(common::LogLevel::kInfo, "client: the MIDI input was opened");
    return true;
}

void ClientMidi::close_midi_input() {
    if (!input_) {
        return;
    }
    stop_input();
    // 止めた後に Panic を送る。止める前だと、Panic の後に届いた Note On が親機で鳴り続けうる。
    ports_.sender.release();
}

void ClientMidi::set_midi_send_muted(bool muted) {
    ports_.sender.set_muted(muted);
}

bool ClientMidi::take_device_lost() noexcept {
    return lost_.exchange(false, std::memory_order_acq_rel);
}

void ClientMidi::on_device_lost() noexcept {
    lost_.store(true, std::memory_order_release);
}

void ClientMidi::stop_input() {
    if (input_) {
        input_->stop();
        input_.reset();
    }
}

}  // namespace vocroz::client
