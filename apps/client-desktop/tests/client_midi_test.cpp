// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機の MIDI の入力（ClientMidi）のテスト。選んだポートだけを開いて届いた MIDI
// を送り口へ渡すこと、
// 開けないポートでほかへ切り替えないこと、閉じるときと送信ミュートにしたときに親機へ Panic を
// 送ること、抜去を知らせることを、MIDI 入力と HostLink のフェイクで確かめる。

#include "client_midi.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_host_link.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_midi_device_catalog.h"
#include "fakes/fake_midi_input.h"

namespace vocroz::client {
namespace {

audio_core::TimestampedMidiMessage note_on(std::uint8_t note) {
    audio_core::TimestampedMidiMessage m;
    m.data = {0x90, note, 100};
    m.size = 3;
    return m;
}

// テストが持つ FakeMidiInput へ処理を回す MidiInput。ClientMidi がポートを破棄した後も、
// テストからポートの状態（止まったか）を見られるようにする。
class ForwardingMidiInput final : public audio_core::MidiInput {
public:
    explicit ForwardingMidiInput(audio_core::FakeMidiInput& target) : target_(target) {}
    [[nodiscard]] common::Result<void, audio_core::AudioDeviceError> start(
        audio_core::MidiInputCallback& callback,
        audio_core::AudioDeviceListener& listener) override {
        return target_.start(callback, listener);
    }
    void stop() noexcept override {
        target_.stop();
    }

private:
    audio_core::FakeMidiInput& target_;
};

class ClientMidiTest : public ::testing::Test {
protected:
    ClientMidiTest() {
        catalog_.set_devices({audio_core::MidiDeviceInfo{.id = "kb-1", .name = "Keyboard"},
                              audio_core::MidiDeviceInfo{.id = "kb-2", .name = "Pads"}});
    }

    // 送った MIDI レーンのメッセージのうち、Panic（種別 0x41 の 1 バイト）の数。
    std::size_t panic_count() const {
        std::size_t count = 0;
        for (const auto& m : link_.sent_midi()) {
            count += m.size() == 1 && m[0] == 0x41 ? 1 : 0;
        }
        return count;
    }

    audio_core::FakeMidiDeviceCatalog catalog_;
    session::FakeHostLink link_;
    session::ClientMidiSender sender_{link_, {}};
    common::FakeLogger logger_;
    std::map<std::string, std::unique_ptr<audio_core::FakeMidiInput>> created_;
    std::vector<std::string> busy_;
    ClientMidi midi_{ClientMidi::Ports{
        .catalog = catalog_,
        .open = [this](const std::string& id) -> std::unique_ptr<audio_core::MidiInput> {
            auto& input = created_[id];
            input = std::make_unique<audio_core::FakeMidiInput>();
            if (std::find(busy_.begin(), busy_.end(), id) != busy_.end()) {
                input->simulate_device_lost();  // start() が失敗するポート
            }
            return std::make_unique<ForwardingMidiInput>(*input);
        },
        .sender = sender_,
        .logger = logger_}};
};

TEST_F(ClientMidiTest, ListsThePortsOfTheCatalog) {
    const auto listed = midi_.list_midi_inputs();
    ASSERT_EQ(listed.size(), 2U);
    EXPECT_EQ(listed[0].id, "kb-1");
    EXPECT_EQ(listed[1].name, "Pads");
    catalog_.set_error(audio_core::AudioDeviceError::kInternal);
    EXPECT_TRUE(midi_.list_midi_inputs().empty());
}

TEST_F(ClientMidiTest, PassesMidiOfTheOpenedPortToTheSenderWhenUnmuted) {
    ASSERT_TRUE(midi_.open_midi_input("kb-1"));
    created_["kb-1"]->receive(note_on(60));
    sender_.flush();
    EXPECT_TRUE(link_.sent_midi().empty());  // 初期ミュート
    midi_.set_midi_send_muted(false);
    created_["kb-1"]->receive(note_on(62));
    sender_.flush();
    EXPECT_EQ(link_.sent_midi().size(), 1U);
}

TEST_F(ClientMidiTest, PortThatCannotStartIsNotReplacedByAnother) {
    busy_ = {"kb-2"};
    ASSERT_TRUE(midi_.open_midi_input("kb-1"));
    EXPECT_FALSE(midi_.open_midi_input("kb-2"));
    // 前のポートは閉じ、ほかのポートへは切り替えない。
    EXPECT_FALSE(created_["kb-1"]->started());
    EXPECT_FALSE(created_["kb-2"]->started());
}

TEST_F(ClientMidiTest, ClosingAfterPlayingSendsPanicAfterStoppingThePort) {
    midi_.set_midi_send_muted(false);
    ASSERT_TRUE(midi_.open_midi_input("kb-1"));
    created_["kb-1"]->receive(note_on(60));
    sender_.flush();
    ASSERT_TRUE(midi_.open_midi_input("kb-2"));  // 選び直し
    EXPECT_FALSE(created_["kb-1"]->started());
    EXPECT_EQ(panic_count(), 1U);
    midi_.close_midi_input();
    EXPECT_FALSE(created_["kb-2"]->started());
    EXPECT_EQ(panic_count(), 1U);  // kb-2 では何も送っていない
}

TEST_F(ClientMidiTest, MutingAfterPlayingSendsPanic) {
    midi_.set_midi_send_muted(false);
    ASSERT_TRUE(midi_.open_midi_input("kb-1"));
    created_["kb-1"]->receive(note_on(60));
    sender_.flush();
    midi_.set_midi_send_muted(true);
    EXPECT_EQ(panic_count(), 1U);
}

TEST_F(ClientMidiTest, ReportsLossOfTheOpenedPortOnce) {
    ASSERT_TRUE(midi_.open_midi_input("kb-1"));
    EXPECT_FALSE(midi_.take_device_lost());
    created_["kb-1"]->simulate_device_lost();
    EXPECT_TRUE(midi_.take_device_lost());
    EXPECT_FALSE(midi_.take_device_lost());
}

}  // namespace
}  // namespace vocroz::client
