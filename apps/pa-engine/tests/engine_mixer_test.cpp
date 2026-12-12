// SPDX-License-Identifier: AGPL-3.0-only
//
// EngineMixer の単体テスト。本物の Mixer を使い、render() の出力で初期ミュート、
// ミュートの解除、ルーティングの適用、受信ストリームの接続、メーターの読み取りを確かめる。

#include "engine_mixer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/midi_input_queue.h"
#include "vocroz/audio_core/mixer.h"

#include "engine_constants.h"
#include "fakes/fake_audio_sink.h"
#include "fakes/fake_audio_source.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_midi_source.h"
#include "fakes/fake_plugin_processor.h"
#include "mixer_graph_builder.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;
namespace cp = control_protocol;

// ゲインランプ（10ms = 480 サンプル）を確実に越えるフレーム数。
constexpr std::size_t kAfterRamp = 1024;
constexpr float kInput = 0.1F;
// 入力ディレイ（500 ms = 24000 サンプル）を満たし、さらに 1 回ぶん余裕を見るコールバックの数。
constexpr double kInputDelayMs = 500.0;
constexpr std::size_t kInputDelaySamples = 24000;
constexpr std::size_t kCallbacksToFillDelay = kInputDelaySamples / kAfterRamp + 2;

// 入力に関わらず一定の値を出すプラグイン。無音の入力から音を作るプラグイン（発振するディレイ、
// ノイズを足すエフェクトなど）の代わり。
class ConstantPluginProcessor final : public ac::PluginProcessor {
public:
    explicit ConstantPluginProcessor(float value) : value_(value) {}

    [[nodiscard]] ac::PluginBusLayout layout() const noexcept override {
        return {};
    }
    [[nodiscard]] std::size_t latency_samples() const noexcept override {
        return 0;
    }
    [[nodiscard]] ac::PluginProcessStatus process(const ac::PluginProcessContext& context) noexcept
        VOCROZ_NONBLOCKING override {
        for (std::size_t ch = 0; ch < layout().output_channels; ++ch) {
            std::fill_n(context.channels[ch], context.frames, value_);
        }
        return ac::PluginProcessStatus::kOk;
    }

private:
    float value_;
};

// 押されている鍵盤があるあいだだけ一定の値を出す、音声入力のない VSTi の代わり。Note On で鳴り、
// Note Off（ベロシティ 0 の Note On を含む）と All Notes Off で止まる。
class NoteSynth final : public ac::PluginProcessor {
public:
    [[nodiscard]] ac::PluginBusLayout layout() const noexcept override {
        return ac::PluginBusLayout{0, 2};
    }
    [[nodiscard]] std::size_t latency_samples() const noexcept override {
        return 0;
    }
    [[nodiscard]] ac::PluginProcessStatus process(const ac::PluginProcessContext& context) noexcept
        VOCROZ_NONBLOCKING override {
        for (const ac::MidiEvent& event : context.midi) {
            apply(event);
        }
        const bool sounding = std::ranges::any_of(held_, [](bool held) { return held; });
        for (std::size_t ch = 0; ch < 2; ++ch) {
            std::fill_n(context.channels[ch], context.frames, sounding ? kInput : 0.0F);
        }
        return ac::PluginProcessStatus::kOk;
    }

private:
    static constexpr std::uint8_t kNoteOn = 0x90;
    static constexpr std::uint8_t kNoteOff = 0x80;
    static constexpr std::uint8_t kControlChange = 0xB0;
    static constexpr std::uint8_t kAllNotesOff = 123;

    void apply(const ac::MidiEvent& event) noexcept {
        const auto status = static_cast<std::uint8_t>(event.data[0] & 0xF0U);
        const auto key = static_cast<std::uint8_t>(event.data[1] & 0x7FU);
        if (status == kNoteOn) {
            held_[key] = event.data[2] != 0;
        } else if (status == kNoteOff) {
            held_[key] = false;
        } else if (status == kControlChange && event.data[1] == kAllNotesOff) {
            held_.fill(false);
        }
    }

    std::array<bool, 128> held_{};
};

// Note On（ノート 60、ベロシティ 100）。
ac::TimestampedMidiMessage note_on_message() {
    ac::TimestampedMidiMessage message;
    message.data = {0x90, 60, 100};
    message.size = 3;
    return message;
}

// 実際に音を保持する遅延（0.5 秒）のプラグインを挿す。ミュートの後もプラグインの中に音が残る。
session::InsertedPlugin delaying_insert(const std::string& id) {
    return session::InsertedPlugin{
        id, std::make_shared<ac::FakePluginProcessor>(ac::PluginBusLayout{}, 24000),
        std::make_shared<ac::PluginFault>()};
}

// 遅延のプラグインの中を音で満たすのに十分なコールバックの回数（30 × 1024 > 24000）。
constexpr int kFillDelayCallbacks = 30;

class EngineMixerTest : public ::testing::Test {
protected:
    EngineMixerTest()
        : mixer_(ac::MixerConfig{kMixerFaderCapacity, kMixerMeterCapacity}),
          engine_(mixer_, logger_) {}

    // 1 回のコールバックぶんを描画し、最後のフレームの L を返す。
    float render_last_left() {
        std::vector<float> out(kAfterRamp * 2, 0.0F);
        mixer_.render(ac::InterleavedBuffer{out, 2});
        engine_.collect();
        return out[out.size() - 2];
    }

    // callbacks 回のコールバックぶんを描画し、L が無音だったフレームの数を返す。
    std::size_t count_silent_left_frames(std::size_t callbacks) {
        std::size_t silent = 0;
        for (std::size_t c = 0; c < callbacks; ++c) {
            std::vector<float> out(kAfterRamp * 2, 1.0F);
            mixer_.render(ac::InterleavedBuffer{out, 2});
            engine_.collect();
            for (std::size_t i = 0; i < out.size(); i += 2) {
                silent += out[i] == 0.0F ? 1 : 0;
            }
        }
        return silent;
    }

    // ch-1 に入力ディレイを付けて音を流し、ディレイが満たされて音が安定するまで描画する。
    void play_delayed_strip(const cp::RoutingConfig& config) {
        add_audible_strip("ch-1");
        ASSERT_TRUE(engine_.apply_routing(config, false, {}));
        for (std::size_t i = 0; i < kCallbacksToFillDelay; ++i) {
            (void)render_last_left();
        }
        ASSERT_NEAR(render_last_left(), kInput, 1e-5F);
    }

    static cp::RoutingConfig delayed_ch1(double delay_ms) {
        cp::RoutingConfig config;
        config.input_delays.push_back({"ch-1", delay_ms});
        return config;
    }

    std::shared_ptr<ac::AudioSource> constant_source() {
        return std::make_shared<ac::FakeAudioSource>(ac::FakeAudioSource::constant(kInput));
    }

    // ストリップを追加して音源をつなぎ、ストリップと Master のミュートを解く。
    void add_audible_strip(const std::string& id) {
        engine_.add_channel(id);
        ASSERT_TRUE(engine_.attach_source(id, constant_source()));
        engine_.set_channel_muted(id, false);
        engine_.set_master_muted(false);
    }

    // ch-1 →（プリフェーダー）→ bus-1 → Master。
    static cp::RoutingConfig prefader_send_through_bus() {
        cp::RoutingConfig config;
        config.buses.push_back(cp::RoutingBus{"bus-1", "A"});
        config.sends.push_back(cp::RoutingSend{"send-1", "ch-1", "bus-1", cp::SendTap::kPreFader});
        config.sends.push_back(
            cp::RoutingSend{"send-2", "bus-1", "master", cp::SendTap::kPostFader});
        return config;
    }

    // ch-1 →（プリフェーダー）→ bus-1 →（tap）→ Master。bus-1 から Master へのセンドの
    // 取り出し位置を tap で選ぶ。
    static cp::RoutingConfig bus_send_to_master(cp::SendTap tap) {
        cp::RoutingConfig config;
        config.buses.push_back(cp::RoutingBus{"bus-1", "A"});
        config.sends.push_back(cp::RoutingSend{"send-1", "ch-1", "bus-1", cp::SendTap::kPreFader});
        config.sends.push_back(cp::RoutingSend{"send-2", "bus-1", "master", tap});
        return config;
    }

    // ストリップから Master への直接の経路を止め、バスを通る音だけを聞けるようにする。
    // ch-1 のプリフェーダーのセンドはストリップのミュートで止まらない。
    void listen_only_through_bus() {
        for (const char* id : {"send-1", "send-2", "bus-1"}) {
            engine_.set_route_muted(id, false);
        }
        engine_.set_channel_muted("ch-1", true);
    }

    common::FakeLogger logger_;
    ac::Mixer mixer_;
    EngineMixer engine_;
};

TEST_F(EngineMixerTest, NewStripWithSourceStaysSilentUntilUnmuted) {
    engine_.add_channel("ch-1");
    ASSERT_TRUE(engine_.attach_source("ch-1", constant_source()));
    // チャンネルと Master はミュートで始まる（初期ミュート）。
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_channel_muted("ch-1", false);
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_master_muted(false);
    EXPECT_GT(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, MutingChannelOrMasterSilencesOutput) {
    add_audible_strip("ch-1");
    ASSERT_GT(render_last_left(), 0.0F);
    engine_.set_channel_muted("ch-1", true);
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_channel_muted("ch-1", false);
    ASSERT_GT(render_last_left(), 0.0F);
    engine_.set_master_muted(true);
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, ReaddedStripStartsMutedAgain) {
    add_audible_strip("ch-1");
    ASSERT_GT(render_last_left(), 0.0F);
    engine_.remove_channel("ch-1");
    EXPECT_EQ(render_last_left(), 0.0F);
    // 返したフェーダーを次のストリップが使っても、前の値（ミュート解除）を引き継がない。
    engine_.add_channel("ch-2");
    ASSERT_TRUE(engine_.attach_source("ch-2", constant_source()));
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, DetachSourceSilencesStrip) {
    add_audible_strip("ch-1");
    ASSERT_GT(render_last_left(), 0.0F);
    engine_.detach_source("ch-1");
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, AttachSourceFailsForUnknownStrip) {
    EXPECT_FALSE(engine_.attach_source("ch-unknown", constant_source()));
}

TEST_F(EngineMixerTest, MasterUnmuteReleasesSafetyMute) {
    add_audible_strip("ch-1");
    mixer_.engage_safety_mute();
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_master_muted(false);
    EXPECT_FALSE(mixer_.is_safety_muted());
    EXPECT_GT(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, NewSendStartsMutedAndUnmutesOnRequest) {
    engine_.add_channel("ch-1");
    ASSERT_TRUE(engine_.attach_source("ch-1", constant_source()));
    engine_.set_master_muted(false);
    // ストリップはミュートのまま、プリフェーダーのセンドでバスに送り、バスから Master に返す。
    // ストリップから Master への結線は暗黙にあるので、センドには書けない。
    const auto config = prefader_send_through_bus();
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    EXPECT_EQ(render_last_left(), 0.0F);

    engine_.set_route_muted("send-1", false);
    engine_.set_route_muted("send-2", false);
    EXPECT_EQ(render_last_left(), 0.0F);
    // バスもミュートで始まる。
    engine_.set_route_muted("bus-1", false);
    EXPECT_GT(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, ReappliedSendKeepsItsFaderState) {
    engine_.add_channel("ch-1");
    ASSERT_TRUE(engine_.attach_source("ch-1", constant_source()));
    engine_.set_master_muted(false);
    auto config = prefader_send_through_bus();
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    for (const char* id : {"send-1", "send-2", "bus-1"}) {
        engine_.set_route_muted(id, false);
    }
    ASSERT_GT(render_last_left(), 0.0F);

    // 同じ entity_id のバスとセンドを残したままバスを足しても、ミュート解除は引き継ぐ。
    config.buses.push_back(cp::RoutingBus{"bus-2", "B"});
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    EXPECT_GT(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, RemovingStripMutesItsSendsBeforeRoutingIsReapplied) {
    add_audible_strip("ch-1");
    ASSERT_TRUE(engine_.apply_routing(prefader_send_through_bus(), false, {}));
    for (const char* id : {"send-1", "send-2", "bus-1"}) {
        engine_.set_route_muted(id, false);
    }

    // session が参照を外した構成を適用し直す前（または適用し直しに失敗したとき）でも、
    // 削除したストリップを送り元にするセンドはグラフから外れてミュートされ、警告が残る。
    engine_.remove_channel("ch-1");
    EXPECT_EQ(render_last_left(), 0.0F);
    const auto entries = logger_.entries();
    EXPECT_TRUE(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.level == common::LogLevel::kWarning;
    }));

    // 同じ ID のストリップが戻っても、外したセンドはミュートのまま（初期ミュート）。
    add_audible_strip("ch-1");
    engine_.set_channel_muted("ch-1", true);
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, RejectsRoutingWithLoopWithoutDelay) {
    cp::RoutingConfig config;
    config.buses.push_back(cp::RoutingBus{"bus-1", "A"});
    config.buses.push_back(cp::RoutingBus{"bus-2", "B"});
    config.sends.push_back(cp::RoutingSend{"send-1", "bus-1", "bus-2", cp::SendTap::kPostFader});
    config.sends.push_back(cp::RoutingSend{"send-2", "bus-2", "bus-1", cp::SendTap::kPostFader});
    EXPECT_FALSE(engine_.apply_routing(config, true, {}));
}

TEST_F(EngineMixerTest, ReadMetersReportsStripsAndMasterSortedById) {
    add_audible_strip("ch-2");
    engine_.add_channel("ch-1");
    (void)render_last_left();

    const auto meters = engine_.read_meters();

    ASSERT_EQ(meters.size(), 3U);
    EXPECT_EQ(meters[0].entity_id, "ch-1");
    EXPECT_EQ(meters[1].entity_id, "ch-2");
    EXPECT_EQ(meters[2].entity_id, "master");
    EXPECT_FALSE(meters[0].peak_db.has_value());
    ASSERT_TRUE(meters[1].peak_db.has_value());
    EXPECT_NEAR(*meters[1].peak_db, -20.0, 0.1);
    EXPECT_TRUE(meters[2].peak_db.has_value());
}

// --- 返送（Minus-Me） ---

TEST_F(EngineMixerTest, ReturnCarriesOtherStripsButNotTheOwnOne) {
    add_audible_strip("ch-1");
    add_audible_strip("ch-2");
    auto sink1 = std::make_shared<ac::FakeAudioSink>();
    auto sink2 = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1"}, sink1));
    ASSERT_TRUE(engine_.attach_return(2, {"ch-2"}, sink2));
    (void)render_last_left();
    // それぞれの返送には、相手のストリップだけが入る（自分の声は入らない）。
    EXPECT_NEAR(sink1->last(), kInput, 1e-5F);
    EXPECT_NEAR(sink2->last(), kInput, 1e-5F);

    // ch-2 をチャンネルミュートすると、ch-1 の返送からも消える（ポストフェーダー）。
    engine_.set_channel_muted("ch-2", true);
    (void)render_last_left();
    EXPECT_EQ(sink1->last(), 0.0F);
}

TEST_F(EngineMixerTest, ReturnIsIndependentOfTheMasterMute) {
    add_audible_strip("ch-1");
    add_audible_strip("ch-2");
    auto sink1 = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1"}, sink1));
    engine_.set_master_muted(true);
    // ハウスの出力を止めても、出演者のモニターは止めない。
    EXPECT_EQ(render_last_left(), 0.0F);
    EXPECT_NEAR(sink1->last(), kInput, 1e-5F);
}

TEST_F(EngineMixerTest, DetachReturnStopsFeedingTheSink) {
    add_audible_strip("ch-1");
    add_audible_strip("ch-2");
    auto sink1 = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1"}, sink1));
    (void)render_last_left();
    const auto received = sink1->received();
    engine_.detach_return(1);
    (void)render_last_left();
    EXPECT_EQ(sink1->received(), received);
}

TEST_F(EngineMixerTest, ReturnOfAClientWithSeveralInputsCarriesOnlyTheOthers) {
    // ch-1 と ch-2 は同じ子機の 2 つの入力、ch-3 は別の子機。
    add_audible_strip("ch-1");
    add_audible_strip("ch-2");
    add_audible_strip("ch-3");
    auto sink = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1", "ch-2"}, sink));
    (void)render_last_left();
    EXPECT_NEAR(sink->last(), kInput, 1e-5F);

    // 子機の入力が 1 本に減ったら、同じキーで自分のストリップの一覧を付け替える。
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1"}, sink));
    (void)render_last_left();
    EXPECT_NEAR(sink->last(), 2.0F * kInput, 1e-5F);
}

TEST_F(EngineMixerTest, ReturnFollowsTheMuteAndGainOfTheBusToMasterSend) {
    // ch-1 は Master へ直接は聞こえないようにミュートし、プリフェーダーのセンドで bus-1 へ送る。
    // ch-2 の子機（キー 2）の返送に、bus-1 → Master のセンドのミュートと音量が効くことを確かめる。
    engine_.add_channel("ch-1");
    ASSERT_TRUE(engine_.attach_source("ch-1", constant_source()));
    engine_.add_channel("ch-2");
    engine_.set_master_muted(false);
    ASSERT_TRUE(engine_.apply_routing(prefader_send_through_bus(), false, {}));
    engine_.set_route_muted("send-1", false);
    engine_.set_route_muted("bus-1", false);
    auto sink = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(2, {"ch-2"}, sink));

    // bus-1 → Master のセンドがミュートの間は、ハウスにも返送にも出ない。
    EXPECT_EQ(render_last_left(), 0.0F);
    EXPECT_EQ(sink->last(), 0.0F);

    // センドを解除して -20 dB にすると、ハウスと返送が同じ 1/10 になる。
    engine_.set_route_muted("send-2", false);
    engine_.set_route_gain("send-2", -20.0);
    EXPECT_NEAR(render_last_left(), kInput * 0.1F, 1e-5F);
    EXPECT_NEAR(sink->last(), kInput * 0.1F, 1e-5F);

    // Master をミュートしても、返送はセンドの音量のまま続く（Master は返送に効かない）。
    engine_.set_master_muted(true);
    EXPECT_EQ(render_last_left(), 0.0F);
    EXPECT_NEAR(sink->last(), kInput * 0.1F, 1e-5F);
}

TEST_F(EngineMixerTest, ReturnOfTheBusOwnerStillExcludesItsOwnVoice) {
    // ch-1 の子機（キー 1）の返送には、ch-1 を含む bus-1 が入らない。
    engine_.add_channel("ch-1");
    ASSERT_TRUE(engine_.attach_source("ch-1", constant_source()));
    engine_.set_master_muted(false);
    ASSERT_TRUE(engine_.apply_routing(prefader_send_through_bus(), false, {}));
    for (const char* id : {"send-1", "bus-1", "send-2"}) {
        engine_.set_route_muted(id, false);
    }
    auto sink = std::make_shared<ac::FakeAudioSink>();
    ASSERT_TRUE(engine_.attach_return(1, {"ch-1"}, sink));
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
    EXPECT_EQ(sink->last(), 0.0F);
}

TEST_F(EngineMixerTest, AttachReturnFailsForUnknownStripOrNullSink) {
    engine_.add_channel("ch-1");
    EXPECT_FALSE(engine_.attach_return(1, {"ch-unknown"}, std::make_shared<ac::FakeAudioSink>()));
    EXPECT_FALSE(engine_.attach_return(1, {}, std::make_shared<ac::FakeAudioSink>()));
    EXPECT_FALSE(engine_.attach_return(1, {"ch-1"}, nullptr));
}

// グラフを組み立て直す操作の後も、入力ディレイで遅らせていた音が途切れないこと。
// 操作の後、ディレイの長さより長く描画して、L の無音のフレームを数える。
TEST_F(EngineMixerTest, AddingAnotherStripKeepsExistingInputDelayHistory) {
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    engine_.add_channel("ch-2");
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), 0U);
}

TEST_F(EngineMixerTest, AttachingSourceToAnotherStripKeepsExistingInputDelayHistory) {
    engine_.add_channel("ch-2");
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    ASSERT_TRUE(engine_.attach_source("ch-2", constant_source()));
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), 0U);
}

TEST_F(EngineMixerTest, RemovingAnotherStripKeepsExistingInputDelayHistory) {
    engine_.add_channel("ch-2");
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    engine_.remove_channel("ch-2");
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), 0U);
}

TEST_F(EngineMixerTest, AttachingReturnKeepsExistingInputDelayHistory) {
    engine_.add_channel("ch-2");
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    ASSERT_TRUE(engine_.attach_return(1, {"ch-2"}, std::make_shared<ac::FakeAudioSink>()));
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), 0U);
}

TEST_F(EngineMixerTest, UnrelatedRoutingEditKeepsExistingInputDelayHistory) {
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    cp::RoutingConfig edited = delayed_ch1(kInputDelayMs);
    edited.buses.push_back(cp::RoutingBus{"bus-1", "A"});
    ASSERT_TRUE(engine_.apply_routing(edited, false, {}));
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), 0U);
}

TEST_F(EngineMixerTest, ChangingTheInputDelayRestartsItFromSilence) {
    play_delayed_strip(delayed_ch1(kInputDelayMs));
    // オペレーターが長さを変えたら、前の長さで遅らせていた音は出さず、新しい長さぶん無音にする。
    ASSERT_TRUE(engine_.apply_routing(delayed_ch1(kInputDelayMs / 2), false, {}));
    EXPECT_EQ(count_silent_left_frames(kCallbacksToFillDelay), kInputDelaySamples / 2);
}

}  // namespace
}  // namespace vocroz::engine

namespace vocroz::engine {
namespace {

TEST_F(EngineMixerTest, AttachedMidiSourceIsPulledEveryCallbackUntilDetached) {
    auto midi = std::make_shared<audio_core::FakeMidiSource>();
    ASSERT_TRUE(engine_.attach_midi_source("device:a", midi));
    // 経路がなくてもグラフが取り出すので、キューはあふれない。
    static_cast<void>(render_last_left());
    const auto pulled = midi->pull_count();
    EXPECT_GT(pulled, 0U);

    engine_.detach_midi_source("device:a");
    static_cast<void>(render_last_left());
    EXPECT_EQ(midi->pull_count(), pulled);
}

TEST_F(EngineMixerTest, AttachingTheSameKeyReplacesTheSource) {
    auto first = std::make_shared<audio_core::FakeMidiSource>();
    auto second = std::make_shared<audio_core::FakeMidiSource>();
    ASSERT_TRUE(engine_.attach_midi_source("strip:ch-1", first));
    ASSERT_TRUE(engine_.attach_midi_source("strip:ch-1", second));
    static_cast<void>(render_last_left());
    EXPECT_EQ(first->pull_count(), 0U);
    EXPECT_GT(second->pull_count(), 0U);
}

TEST_F(EngineMixerTest, AttachMidiSourceRejectsNull) {
    EXPECT_FALSE(engine_.attach_midi_source("device:a", nullptr));
}

TEST_F(EngineMixerTest, RemovingAStripNotifiesAndDetachesItsMidi) {
    std::vector<std::string> removed;
    engine_.set_strip_removal_handler([&](const std::string& id) { removed.push_back(id); });
    engine_.add_channel("ch-1");
    auto midi = std::make_shared<audio_core::FakeMidiSource>();
    ASSERT_TRUE(engine_.attach_midi_source(strip_midi_key("ch-1"), midi));

    engine_.remove_channel("ch-1");
    EXPECT_EQ(removed, (std::vector<std::string>{"ch-1"}));
    const auto pulled = midi->pull_count();
    static_cast<void>(render_last_left());
    EXPECT_EQ(midi->pull_count(), pulled);
}

TEST_F(EngineMixerTest, MasterMuteSilencesTheSoundLeftInAMasterInsert) {
    add_audible_strip("ch-1");
    cp::RoutingConfig config;
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "master", "delay"});
    const std::vector<session::InsertedPlugin> plugins{delaying_insert("fx-1")};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));
    for (int i = 0; i < kFillDelayCallbacks; ++i) {
        (void)render_last_left();
    }
    ASSERT_NEAR(render_last_left(), kInput, 1e-5F);

    engine_.set_master_muted(true);
    EXPECT_EQ(render_last_left(), 0.0F);
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, MasterStaysMutedAgainstAnInsertThatMakesSoundFromSilence) {
    cp::RoutingConfig config;
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "master", "gen"});
    const std::vector<session::InsertedPlugin> plugins{
        session::InsertedPlugin{"fx-1", std::make_shared<ConstantPluginProcessor>(kInput),
                                std::make_shared<ac::PluginFault>()}};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));

    // ストリップがなく、Master は初期ミュートのまま。プラグインが作る音も出さない。
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_master_muted(false);
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
    engine_.set_master_muted(true);
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, BusMuteSilencesTheSoundLeftInABusInsert) {
    add_audible_strip("ch-1");
    auto config = prefader_send_through_bus();
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "bus-1", "delay"});
    const std::vector<session::InsertedPlugin> plugins{delaying_insert("fx-1")};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));
    for (const char* id : {"send-1", "send-2", "bus-1"}) {
        engine_.set_route_muted(id, false);
    }
    // ストリップから Master への直接の経路を止め、バスを通る音だけを聞く（プリフェーダーの
    // センドはストリップのミュートで止まらない）。
    engine_.set_channel_muted("ch-1", true);
    for (int i = 0; i < kFillDelayCallbacks; ++i) {
        (void)render_last_left();
    }
    ASSERT_GT(render_last_left(), 0.0F);

    engine_.set_route_muted("bus-1", true);
    EXPECT_EQ(render_last_left(), 0.0F);
    EXPECT_EQ(render_last_left(), 0.0F);
}

// 入力を半分の大きさにして通す、遅延のないプラグイン。出力の値で、音がプラグインを通ったかを確かめる。
session::InsertedPlugin halving_insert(const std::string& id) {
    return session::InsertedPlugin{
        id, std::make_shared<ac::FakePluginProcessor>(ac::PluginBusLayout{}, 0, 0.5F),
        std::make_shared<ac::PluginFault>()};
}

TEST_F(EngineMixerTest, BusInsertAcceptsAPreFaderSendFromTheBus) {
    add_audible_strip("ch-1");
    auto config = bus_send_to_master(cp::SendTap::kPreFader);
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "bus-1", "pass"});
    const std::vector<session::InsertedPlugin> plugins{halving_insert("fx-1")};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));
    listen_only_through_bus();

    // プリフェーダーのセンドは挿入を通った音を、バスのフェーダーの手前で取る。
    EXPECT_NEAR(render_last_left(), kInput * 0.5F, 1e-5F);
    // バスのフェーダーとミュートはプリフェーダーのセンドに効かない。
    engine_.set_route_gain("bus-1", -20.0);
    EXPECT_NEAR(render_last_left(), kInput * 0.5F, 1e-5F);
    engine_.set_route_muted("bus-1", true);
    EXPECT_NEAR(render_last_left(), kInput * 0.5F, 1e-5F);
}

TEST_F(EngineMixerTest, PostFaderSendFromABusWithAnInsertFollowsTheBusFader) {
    add_audible_strip("ch-1");
    auto config = bus_send_to_master(cp::SendTap::kPostFader);
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "bus-1", "pass"});
    const std::vector<session::InsertedPlugin> plugins{halving_insert("fx-1")};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));
    listen_only_through_bus();

    EXPECT_NEAR(render_last_left(), kInput * 0.5F, 1e-5F);
    engine_.set_route_gain("bus-1", -20.0);
    EXPECT_NEAR(render_last_left(), kInput * 0.05F, 1e-5F);
    engine_.set_route_muted("bus-1", true);
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerTest, PreFaderSendFromABusSurvivesAddingLoadingAndRemovingAnInsert) {
    add_audible_strip("ch-1");
    auto config = bus_send_to_master(cp::SendTap::kPreFader);
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    listen_only_through_bus();
    engine_.set_route_muted("bus-1", true);
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);

    // 読み込みの済んでいない挿入を足すと、バスを通る経路を切って無音にする。適用は失敗しない。
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "bus-1", "pass"});
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    EXPECT_EQ(render_last_left(), 0.0F);

    // 読み込みが済むと、挿入を通った音がプリフェーダーのセンドで届く。
    const std::vector<session::InsertedPlugin> plugins{halving_insert("fx-1")};
    ASSERT_TRUE(engine_.apply_routing(config, false, plugins));
    EXPECT_NEAR(render_last_left(), kInput * 0.5F, 1e-5F);

    // 挿入を外すと、もとの音に戻る。バスのミュートは保たれ、プリフェーダーのセンドに効かない。
    config.inserts.clear();
    ASSERT_TRUE(engine_.apply_routing(config, false, {}));
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
}

// MIDI キーボード kb → 音源 inst-1（VSTi）→ Master。音源の段とストリップのない Master の
// ミュートを解き、VSTi が鳴らした音だけを聞く（docs/adr/0056-instrument-and-midi-routing.md）。
class EngineMixerInstrumentTest : public EngineMixerTest {
protected:
    EngineMixerInstrumentTest() : keyboard_(std::make_shared<ac::MidiInputQueue>()) {}

    static cp::RoutingConfig keyboard_to_instrument() {
        cp::RoutingConfig config;
        config.instruments.push_back(cp::RoutingInstrument{"inst-1", "Piano", "synth", "master"});
        config.midi_routes.push_back(
            cp::RoutingMidiRoute{"midi-1", cp::MidiSourceKind::kDevice, "kb", "inst-1"});
        return config;
    }

    std::vector<session::InsertedPlugin> synth() const {
        return {session::InsertedPlugin{"inst-1", synth_, std::make_shared<ac::PluginFault>()}};
    }

    void play_with(const cp::RoutingConfig& config) {
        ASSERT_TRUE(engine_.attach_midi_source(device_midi_key("kb"), keyboard_));
        ASSERT_TRUE(engine_.apply_routing(config, false, synth()));
        engine_.set_master_muted(false);
        engine_.set_route_muted("inst-1", false);
    }

    std::shared_ptr<NoteSynth> synth_ = std::make_shared<NoteSynth>();
    std::shared_ptr<ac::MidiInputQueue> keyboard_;
};

TEST_F(EngineMixerInstrumentTest, MidiFromTheKeyboardPlaysTheInstrumentIntoTheMaster) {
    play_with(keyboard_to_instrument());
    EXPECT_EQ(render_last_left(), 0.0F);
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
    auto note_off = note_on_message();
    note_off.data = {0x80, 60, 0};
    ASSERT_TRUE(keyboard_->push(note_off));
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerInstrumentTest, InstrumentStartsMutedAndFollowsItsFader) {
    ASSERT_TRUE(engine_.attach_midi_source(device_midi_key("kb"), keyboard_));
    ASSERT_TRUE(engine_.apply_routing(keyboard_to_instrument(), false, synth()));
    engine_.set_master_muted(false);
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    // 音源の段は初期ミュート。
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_route_muted("inst-1", false);
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
    engine_.set_route_gain("inst-1", -20.0);
    EXPECT_NEAR(render_last_left(), kInput * 0.1F, 1e-5F);
}

TEST_F(EngineMixerInstrumentTest, RemovingTheMidiRouteSendsNoteOffToTheInstrument) {
    play_with(keyboard_to_instrument());
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    ASSERT_NEAR(render_last_left(), kInput, 1e-5F);
    auto without_route = keyboard_to_instrument();
    without_route.midi_routes.clear();
    ASSERT_TRUE(engine_.apply_routing(without_route, false, synth()));
    // 経路を外した後の最初のブロックで、発音中のノートに Note Off が届く。
    EXPECT_EQ(render_last_left(), 0.0F);
    // 外した経路の MIDI はもう届かない。
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerInstrumentTest, PanicStopsTheHeldNotes) {
    play_with(keyboard_to_instrument());
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    ASSERT_NEAR(render_last_left(), kInput, 1e-5F);
    keyboard_->request_panic();
    EXPECT_EQ(render_last_left(), 0.0F);
    // Panic の後に弾けば、また鳴る。
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
}

TEST_F(EngineMixerInstrumentTest, UnpluggedKeyboardStopsTheHeldNotes) {
    play_with(keyboard_to_instrument());
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    ASSERT_NEAR(render_last_left(), kInput, 1e-5F);
    // 抜去: DeviceMidiInputs がキューに Panic を求め、DeviceMidiRelay がグラフから外す。
    keyboard_->request_panic();
    engine_.detach_midi_source(device_midi_key("kb"));
    EXPECT_EQ(render_last_left(), 0.0F);
}

TEST_F(EngineMixerInstrumentTest, InstrumentFeedsABusWhenTargeted) {
    auto config = keyboard_to_instrument();
    config.buses.push_back(cp::RoutingBus{"bus-1", "A"});
    config.sends.push_back(cp::RoutingSend{"send-1", "bus-1", "master", cp::SendTap::kPostFader});
    config.instruments[0].target = "bus-1";
    play_with(config);
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    // バスとバスから Master へのセンドがミュートのあいだは聞こえない。
    EXPECT_EQ(render_last_left(), 0.0F);
    engine_.set_route_muted("bus-1", false);
    engine_.set_route_muted("send-1", false);
    EXPECT_NEAR(render_last_left(), kInput, 1e-5F);
}

TEST_F(EngineMixerInstrumentTest, InstrumentWithoutLoadedPluginIsSilent) {
    ASSERT_TRUE(engine_.attach_midi_source(device_midi_key("kb"), keyboard_));
    ASSERT_TRUE(engine_.apply_routing(keyboard_to_instrument(), false, {}));
    engine_.set_master_muted(false);
    engine_.set_route_muted("inst-1", false);
    ASSERT_TRUE(keyboard_->push(note_on_message()));
    EXPECT_EQ(render_last_left(), 0.0F);
}

}  // namespace
}  // namespace vocroz::engine
