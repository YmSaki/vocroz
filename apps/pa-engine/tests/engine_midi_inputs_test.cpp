// SPDX-License-Identifier: AGPL-3.0-only
//
// EngineMidiInputs の単体テスト。開くデバイスの選択が渡し先へ届くことと、Panic が MIDI デバイスと
// 子機の両方のキューへ届くことを確かめる。

#include "engine_midi_inputs.h"

#include <chrono>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/mixer.h"

#include "engine_constants.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;
using std::chrono_literals::operator""ms;

ac::MidiPullResult pull(ac::MidiInputQueue& queue) {
    std::vector<ac::MidiEvent> events(4);
    ac::MidiBlockClock clock;
    clock.frames = ac::kBlockSize;
    return queue.pull(clock, events);
}

class EngineMidiInputsTest : public ::testing::Test {
protected:
    EngineMidiInputsTest()
        : mixer_(ac::MixerConfig{kMixerFaderCapacity, kMixerMeterCapacity}),
          engine_mixer_(mixer_, logger_),
          relay_(loop_, engine_mixer_),
          inbox_(clock_),
          inputs_(EngineMidiInputs::Ports{relay_, inbox_,
                                          [this](std::set<std::string, std::less<>> ids) {
                                              selections_.push_back(std::move(ids));
                                          }}) {}

    // ループに積まれた処理を、このスレッドで実行し終える。
    void drain() {
        loop_.post([this] { loop_.request_stop(); });
        loop_.run(1000ms, [] {});
    }

    common::FakeLogger logger_;
    common::FakeClock clock_;
    ac::Mixer mixer_;
    EngineMixer engine_mixer_;
    ControlLoop loop_;
    DeviceMidiRelay relay_;
    session::PeerMidiInbox inbox_;
    std::vector<std::set<std::string, std::less<>>> selections_;
    EngineMidiInputs inputs_;
};

TEST_F(EngineMidiInputsTest, PassesTheSelectedDevicesWithoutDuplicates) {
    inputs_.use_devices({"b", "a", "b"});
    ASSERT_EQ(selections_.size(), 1U);
    EXPECT_EQ(selections_[0], (std::set<std::string, std::less<>>{"a", "b"}));
}

TEST_F(EngineMidiInputsTest, PanicReachesDeviceAndPeerQueues) {
    auto device = std::make_shared<ac::MidiInputQueue>();
    relay_.on_midi_device_opened("a", device);
    drain();
    auto peer = inbox_.admit(7, "ch1");
    inputs_.panic_all();
    EXPECT_TRUE(pull(*device).panic);
    EXPECT_TRUE(pull(*peer).panic);
}

}  // namespace
}  // namespace vocroz::engine
