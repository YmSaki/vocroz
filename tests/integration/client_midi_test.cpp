// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機の MIDI の結合テスト（docs/adr/0029-midi-and-vsti.md、docs/adr/0059-client-midi-send.md）。
// 子機で選んだ MIDI 機器の打鍵が、子機の送り口（ClientMidiSender）、信頼制御層の MIDI レーン、
// 試験基盤のネットワーク、親機の受け口（PeerMidiInbox）とストリップのキューを通り、audio-core の
// グラフの MIDI の経路で親機の音源（VSTi のフェイク）に届くことを確かめる。
// 承認前と送信ミュート中は届かないこと、送信ミュート、MIDI 機器の抜去、回線の途絶、子機の停止で
// 音が残らないこと、欠損と揺れのある回線でもノートが抜けず順序が保たれることも確かめる。
// docs/testing/beta5-midi.md の B5-13（1〜3）と B5-14 の自動の代わり。

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/graph_description.h"
#include "vocroz/audio_core/midi_message.h"
#include "vocroz/audio_core/mixer.h"
#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/test_harness/ensemble_simulation.h"
#include "vocroz/test_harness/simulated_client.h"
#include "vocroz/transport/constants.h"

#include "fakes/fake_plugin_processor.h"

namespace vocroz::test_harness {
namespace {

namespace cp = control_protocol;
using namespace std::chrono_literals;

constexpr std::uint8_t kNoteOn = 0x90;
constexpr std::uint8_t kNoteOff = 0x80;
constexpr std::uint8_t kControlChange = 0xB0;
constexpr std::uint8_t kVelocity = 100;
constexpr std::uint8_t kPedalDown = 127;

// 音源が受け取ったイベントを順に追い、鳴りっぱなしのノートか踏まれたままのペダルが残っていれば
// true を返す。Panic は Note Off とペダルのオフ（CC 64 = 0）で届く。
bool has_stuck_notes(const audio_core::FakePluginProcessor& synth) {
    std::array<std::array<bool, audio_core::kMidiNotes>, audio_core::kMidiChannels> notes{};
    std::array<bool, audio_core::kMidiChannels> pedals{};
    for (const auto& received : synth.received_midi()) {
        const auto& e = received.event;
        const std::uint8_t channel = audio_core::channel_of(e);
        if (audio_core::is_note_on(e)) {
            notes[channel][e.data[1]] = true;
        } else if (audio_core::is_note_off(e)) {
            notes[channel][e.data[1]] = false;
        } else if (const auto pedal = audio_core::sustain_pedal_of(e)) {
            pedals[channel] = *pedal;
        }
    }
    for (std::size_t ch = 0; ch < audio_core::kMidiChannels; ++ch) {
        if (pedals[ch]) {
            return true;
        }
        for (const bool on : notes[ch]) {
            if (on) {
                return true;
            }
        }
    }
    return false;
}

// 音源が受け取った Note On の音の高さ（受け取った順）。
std::vector<std::uint8_t> played_notes(const audio_core::FakePluginProcessor& synth) {
    std::vector<std::uint8_t> out;
    for (const auto& received : synth.received_midi()) {
        if (audio_core::is_note_on(received.event)) {
            out.push_back(received.event.data[1]);
        }
    }
    return out;
}

class ClientMidiTest : public ::testing::Test {
protected:
    void create(const std::string& link) {
        EnsembleConfig config;
        config.client_names = {"Keys"};
        config.link = netsim::parse_fault_profile(link).value();
        simulation_ = std::make_unique<EnsembleSimulation>(std::move(config));
        instrument_ =
            std::make_unique<audio_core::Mixer>(audio_core::MixerConfig{}, simulation_->clock());
    }

    SimulatedClient& client() {
        return simulation_->client(0);
    }

    cp::MixerSnapshot host_snapshot() {
        return simulation_->host().session().snapshot();
    }

    // 時間を進め、親機の出力のコールバックごとに音源のグラフも 1 ブロック処理する（製品では
    // 同じオーディオスレッドで Master と一緒に処理する）。
    void play(std::chrono::milliseconds duration) {
        simulation_->run(
            static_cast<std::uint64_t>(duration.count()) * transport::kSampleRate / 1000, {},
            [this](std::uint64_t, std::span<const float> block) {
                output_.resize(block.size() * 2);
                instrument_->render(audio_core::InterleavedBuffer{output_, 2});
            });
        instrument_->collect_garbage();
    }

    void start_session_and_select_midi() {
        ASSERT_TRUE(
            simulation_->host_command(host_snapshot().session.entity_id, cp::CreateSession{}));
        ASSERT_TRUE(simulation_->invite());
        ASSERT_TRUE(simulation_->client_command(0, cp::SelectMidiInput{kHarnessMidiInputId}));
        ASSERT_TRUE(client().session().snapshot().send_muted);
    }

    // 子機が参加を申請し、承認されるまで進め、承認したストリップの MIDI を音源につなぐ。
    void join_and_approve() {
        ASSERT_TRUE(simulation_->client_command(0, cp::Join{*simulation_->invite()}));
        // 欠損のある回線では申請と承認が再送で遅れるので、届くまで待つ。
        for (int i = 0; i < 30 && host_snapshot().pending.empty(); ++i) {
            play(100ms);
        }
        const auto pending = host_snapshot().pending;
        ASSERT_EQ(pending.size(), 1U);
        ASSERT_TRUE(simulation_->host_command(pending[0].entity_id, cp::ApproveParticipant{}));
        for (int i = 0;
             i < 30 && client().session().snapshot().client_state != cp::ClientState::kConnected;
             ++i) {
            play(100ms);
        }
        ASSERT_EQ(client().session().snapshot().client_state, cp::ClientState::kConnected);
        ASSERT_EQ(host_snapshot().channels.size(), 1U);
        connect_instrument(host_snapshot().channels[0].entity_id);
    }

    // 親機のルーティングで「子機のストリップ → 音源」の MIDI の経路を作ったときのグラフ
    // （pa-engine の mixer_graph_builder が組む形の MIDI の部分）。
    void connect_instrument(const std::string& strip_id) {
        const auto queue = simulation_->host().midi_queue(strip_id);
        ASSERT_NE(queue, nullptr);
        audio_core::GraphDescription graph;
        graph.nodes = {audio_core::NodeSpec::make_plugin(audio_core::NodeId{1}, synth_)};
        graph.midi_sources = {{audio_core::MidiSourceId{1}, queue}};
        graph.midi_connections = {{audio_core::MidiSourceId{1}, audio_core::NodeId{1}}};
        ASSERT_TRUE(instrument_->apply_graph(graph).has_value());
    }

    void set_send_mute(bool muted) {
        ASSERT_TRUE(simulation_->client_command(0, cp::SetSendMute{muted}));
    }

    // 鍵盤とペダルを押さえる。
    void hold_note_and_pedal(std::uint8_t note) {
        client().play_midi(kControlChange, audio_core::kMidiSustainController, kPedalDown);
        client().play_midi(kNoteOn, note, kVelocity);
    }

    std::unique_ptr<EnsembleSimulation> simulation_;
    std::shared_ptr<audio_core::FakePluginProcessor> synth_ =
        std::make_shared<audio_core::FakePluginProcessor>(audio_core::PluginBusLayout{0, 2});
    std::unique_ptr<audio_core::Mixer> instrument_;
    std::vector<float> output_;
};

// 承認前と送信ミュート中の打鍵は音源に届かず、承認して送信ミュートを解いた後の打鍵だけが
// 送った順に届く（B5-14 の 1 と 2、初期ミュート）。
TEST_F(ClientMidiTest, DeliversMidiToHostInstrumentOnlyAfterApprovalAndUnmute) {
    create("delay=10ms,jitter=2ms,seed=5");
    start_session_and_select_midi();
    // 参加の申請中に送信ミュートを解いて弾く。親機は承認前の接続の MIDI を捨てる。
    ASSERT_TRUE(simulation_->client_command(0, cp::Join{*simulation_->invite()}));
    play(300ms);
    set_send_mute(false);
    client().play_midi(kNoteOn, 50, kVelocity);
    client().play_midi(kNoteOff, 50, 0);
    play(200ms);
    EXPECT_GE(simulation_->host().rejected_midi_messages(), 1U);
    const auto pending = host_snapshot().pending;
    ASSERT_EQ(pending.size(), 1U);
    ASSERT_TRUE(simulation_->host_command(pending[0].entity_id, cp::ApproveParticipant{}));
    play(300ms);
    ASSERT_EQ(host_snapshot().channels.size(), 1U);
    connect_instrument(host_snapshot().channels[0].entity_id);

    // 送信ミュート中の打鍵は送らない。
    set_send_mute(true);
    client().play_midi(kNoteOn, 55, kVelocity);
    client().play_midi(kNoteOff, 55, 0);
    play(200ms);
    EXPECT_TRUE(synth_->received_midi().empty());

    set_send_mute(false);
    client().play_midi(kNoteOn, 60, kVelocity);
    play(50ms);
    client().play_midi(kNoteOff, 60, 0);
    client().play_midi(kNoteOn, 64, kVelocity);
    play(50ms);
    client().play_midi(kNoteOff, 64, 0);
    play(200ms);
    EXPECT_EQ(played_notes(*synth_), (std::vector<std::uint8_t>{60, 64}));
    EXPECT_FALSE(has_stuck_notes(*synth_));
}

// 片道 10ms の回線で、打鍵から音源の処理までが回線の遅延とブロック 1 つ程度に収まる
// （子機はコントロールスレッドの周期を待たずに送る）。
TEST_F(ClientMidiTest, ReachesInstrumentWithinNetworkDelayPlusABlock) {
    create("delay=10ms,seed=5");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    play(100ms);
    const std::size_t calls_before = synth_->process_count();
    client().play_midi(kNoteOn, 60, kVelocity);
    play(40ms);
    ASSERT_EQ(synth_->received_midi().size(), 1U);
    const std::size_t blocks = synth_->received_midi()[0].call - calls_before;
    // 10ms は 480 サンプル（3.75 ブロック）。届いたブロックの先頭で鳴らすので、5 ブロック目まで。
    EXPECT_LE(blocks, 5U);
    client().play_midi(kNoteOff, 60, 0);
    play(50ms);
    EXPECT_FALSE(has_stuck_notes(*synth_));
}

// 鍵盤とペダルを押さえたまま送信ミュートにすると、親機の音源の音とペダルの響きが止まる。
TEST_F(ClientMidiTest, MutingWhileHoldingReleasesNotesAndPedal) {
    create("delay=10ms,jitter=2ms,seed=6");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    hold_note_and_pedal(60);
    play(100ms);
    ASSERT_TRUE(has_stuck_notes(*synth_));
    set_send_mute(true);
    play(100ms);
    EXPECT_FALSE(has_stuck_notes(*synth_));
    // 解除の後に弾き直した音は鳴る（Panic で経路は外れない）。
    set_send_mute(false);
    client().play_midi(kNoteOn, 62, kVelocity);
    play(100ms);
    EXPECT_EQ(played_notes(*synth_).back(), 62);
}

// 押さえたまま子機の MIDI 機器を抜くと、親機の音源の音が止まる。
TEST_F(ClientMidiTest, UnpluggingClientMidiDeviceReleasesNotes) {
    create("delay=10ms,jitter=2ms,seed=7");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    hold_note_and_pedal(60);
    play(100ms);
    ASSERT_TRUE(has_stuck_notes(*synth_));
    client().unplug_midi();
    play(100ms);
    EXPECT_FALSE(has_stuck_notes(*synth_));
    EXPECT_TRUE(client().session().snapshot().midi_input_missing);
}

// 押さえたまま回線が途絶えると、親機は受信の途絶（LOST の手前）で音を止める。回線が戻って
// 再接続した後に弾いた音は、同じストリップの音源に届く（B5-13 の 2）。
TEST_F(ClientMidiTest, LinkOutageReleasesHeldNotesAndPlayingResumesAfterReconnect) {
    create("delay=10ms,jitter=2ms,seed=8");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    hold_note_and_pedal(60);
    play(100ms);
    ASSERT_TRUE(has_stuck_notes(*synth_));
    simulation_->disconnect(0);
    play(6s);
    EXPECT_FALSE(has_stuck_notes(*synth_));

    simulation_->restore(0);
    play(5s);
    ASSERT_EQ(client().session().snapshot().client_state, cp::ClientState::kConnected);
    // 途絶の後の離鍵とペダルのオフが遅れて届いても、音は戻らない。
    client().play_midi(kNoteOff, 60, 0);
    client().play_midi(kControlChange, audio_core::kMidiSustainController, 0);
    if (client().session().snapshot().send_muted) {
        set_send_mute(false);
    }
    client().play_midi(kNoteOn, 67, kVelocity);
    client().play_midi(kNoteOff, 67, 0);
    play(300ms);
    EXPECT_EQ(played_notes(*synth_).back(), 67);
    EXPECT_FALSE(has_stuck_notes(*synth_));
}

// 押さえたまま子機が止まる（remote-pa の強制終了）と、親機は受信の途絶で音を止める（B5-13 の 3）。
// 親機から見ると、子機の停止は回線が二度と戻らない途絶と同じ。
TEST_F(ClientMidiTest, ClientThatStopsLeavesNoStuckNotes) {
    create("delay=10ms,jitter=2ms,seed=9");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    hold_note_and_pedal(60);
    play(100ms);
    ASSERT_TRUE(has_stuck_notes(*synth_));
    simulation_->disconnect(0);
    play(8s);
    EXPECT_FALSE(has_stuck_notes(*synth_));
}

// 50ms の揺れと 5% の欠損のある回線で 100 回打鍵しても、抜けたノート、二重のノート、鳴り続ける
// ノートがなく、送った順に届く（B5-14 の 3。MIDI は信頼制御層で再送され、順序が保たれる）。
TEST_F(ClientMidiTest, LossyJitteryLinkDeliversEveryNoteOnceInOrder) {
    create("delay=10ms,jitter=50ms,loss=0.05,seed=10");
    start_session_and_select_midi();
    join_and_approve();
    set_send_mute(false);
    std::vector<std::uint8_t> sent;
    for (int i = 0; i < 100; ++i) {
        const auto note = static_cast<std::uint8_t>(36 + (i % 48));
        sent.push_back(note);
        client().play_midi(kNoteOn, note, kVelocity);
        play(25ms);
        client().play_midi(kNoteOff, note, 0);
        play(25ms);
    }
    play(2s);
    EXPECT_EQ(played_notes(*synth_), sent);
    EXPECT_FALSE(has_stuck_notes(*synth_));
}

}  // namespace
}  // namespace vocroz::test_harness
