// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機モードの組み立て（ClientRuntime）のテスト。UI の hello にスナップショットで応えること、
// 入力デバイスの一覧と選択がキャプチャまで届くこと、参加の操作から招待の解決とランデブーの登録まで
// 進むこと、入力のメーターを UI へ送ること、返送の出力デバイスの選択と抜去を、アダプターの
// フェイクで確かめる。

#include "client_runtime.h"

#include <chrono>
#include <map>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/session/invite_code.h"

#include "fakes/fake_audio_device_catalog.h"
#include "fakes/fake_audio_input.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"
#include "fakes/fake_midi_device_catalog.h"
#include "fakes/fake_midi_input.h"
#include "fakes/fake_network_environment.h"
#include "fakes/fake_output_device_opener.h"
#include "fakes/fake_random_source.h"
#include "fakes/fake_rendezvous_client.h"
#include "fakes/fake_settings_store.h"
#include "fakes/fake_udp_endpoint.h"

namespace vocroz::client {
namespace {

using namespace std::chrono_literals;
namespace cp = control_protocol;

const network::UdpAddress kServer =
    network::UdpAddress::from_ipv4({198, 51, 100, 1}, kRendezvousUdpPort);

class FakeInputs final : public InputDeviceOpener {
public:
    [[nodiscard]] common::Result<std::unique_ptr<audio_core::AudioInput>,
                                 audio_core::AudioDeviceError>
    open(std::string_view device_id) override {
        opened.emplace_back(device_id);
        auto input = std::make_unique<audio_core::FakeAudioInput>();
        last = input.get();
        return std::unique_ptr<audio_core::AudioInput>(std::move(input));
    }
    std::vector<std::string> opened;
    audio_core::FakeAudioInput* last = nullptr;
};

class ClientRuntimeTest : public ::testing::Test {
protected:
    ClientRuntimeTest() {
        devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                             {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"}});
        devices_.set_devices(audio_core::AudioDeviceDirection::kOutput,
                             {audio_core::AudioDeviceInfo{.id = "spk-1", .name = "Headphones"}});
        outputs_.available = {"spk-1"};
        environment_.resolved = {kServer};
        midi_devices_.set_devices({audio_core::MidiDeviceInfo{.id = "kb-1", .name = "Keyboard"}});
        settings_.client() = session::ClientSettings{"Alice", "mic-1", 0.0};
        runtime_ = ClientRuntime::create(
                       ClientRuntime::Ports{
                           .ui_channel = channel_,
                           .endpoint = endpoint_,
                           .router = router_,
                           .inbox = inbox_,
                           .path = path_,
                           .returns = *returns_,
                           .environment = environment_,
                           .devices = devices_,
                           .inputs = inputs_,
                           .app_audio = app_audio_,
                           .outputs = outputs_,
                           .midi_devices = midi_devices_,
                           .midi_inputs =
                               [this](const std::string& id) {
                                   midi_opened_.push_back(id);
                                   auto input = std::make_unique<audio_core::FakeMidiInput>();
                                   midi_input_ = input.get();
                                   return std::unique_ptr<audio_core::MidiInput>(std::move(input));
                               },
                           .midi_wakeup = [this] { ++midi_wakeups_; },
                           .rendezvous = rendezvous_,
                           .invites = invites_,
                           .settings = settings_,
                           .random = random_,
                           .clock = clock_,
                           .logger = logger_},
                       ClientRuntime::Config{.rendezvous_host = "rendezvous.example",
                                             .rendezvous_port = kRendezvousUdpPort,
                                             .encoder = {}})
                       .value();
        runtime_->start();
    }

    // UI に送ったメッセージをデコードして返し、記録を進める。
    std::vector<cp::EngineToUiMessage> take_ui_messages() {
        std::vector<cp::EngineToUiMessage> out;
        const auto sent = channel_.sent();
        for (; read_ < sent.size(); ++read_) {
            out.push_back(cp::decode_engine_to_ui(sent[read_]).value());
        }
        return out;
    }

    std::optional<cp::ClientSnapshot> latest_snapshot() {
        std::optional<cp::ClientSnapshot> snapshot;
        for (const auto& m : take_ui_messages()) {
            if (const auto* s = std::get_if<cp::ClientSnapshotEvent>(&m)) {
                snapshot = s->snapshot;
            } else if (const auto* u = std::get_if<cp::ClientUpdated>(&m)) {
                snapshot = u->client;
            }
        }
        return snapshot;
    }

    void send_ui(const cp::UiToEngineMessage& message) {
        channel_.deliver(cp::encode_ui_to_engine(message));
    }

    cp::FakeMessageChannel channel_;
    network::FakeUdpEndpoint endpoint_;
    PeerInbox inbox_;
    std::unique_ptr<transport::PlayoutStream> returns_ =
        transport::PlayoutStream::create(transport::PlayoutConfig{}).value();
    HostReceivePath path_{inbox_, *returns_};
    network::ReceiveRouter router_{path_};
    FakeNetworkEnvironment environment_;
    audio_core::FakeAudioDeviceCatalog devices_;
    FakeInputs inputs_;
    FakeInputs app_audio_;
    FakeOutputDeviceOpener outputs_;
    audio_core::FakeMidiDeviceCatalog midi_devices_;
    std::vector<std::string> midi_opened_;
    audio_core::FakeMidiInput* midi_input_ = nullptr;
    int midi_wakeups_ = 0;
    session::FakeRendezvousClient rendezvous_;
    InviteInbox invites_;
    session::FakeSettingsStore settings_;
    transport::FakeRandomSource random_;
    common::FakeClock clock_;
    common::FakeLogger logger_;
    std::unique_ptr<ClientRuntime> runtime_;
    std::size_t read_ = 0;
};

TEST_F(ClientRuntimeTest, AnswersHelloWithMutedSnapshot) {
    send_ui(cp::Hello{});
    const auto snapshot = latest_snapshot();
    ASSERT_TRUE(snapshot);
    EXPECT_EQ(snapshot->client_state, cp::ClientState::kDisconnected);
    EXPECT_TRUE(snapshot->send_muted);
    ASSERT_EQ(snapshot->input_devices.size(), 1U);
    EXPECT_EQ(snapshot->input_devices[0].id, "mic-1");
}

TEST_F(ClientRuntimeTest, ShowInviteSendsInviteToUiWithoutJoining) {
    send_ui(cp::Hello{});
    take_ui_messages();
    runtime_->show_invite("vocroz://join?code=7KQ2-M9XD");
    const auto messages = take_ui_messages();
    ASSERT_EQ(messages.size(), 1U);
    EXPECT_EQ(std::get<cp::InviteReceived>(messages[0]).invite, "vocroz://join?code=7KQ2-M9XD");
    // 入力欄に入れるだけで、招待の解決（参加）は始めない。
    EXPECT_TRUE(rendezvous_.resolutions().empty());
    EXPECT_FALSE(runtime_->in_session());
}

TEST_F(ClientRuntimeTest, ResendsLatestForwardedInviteAfterHello) {
    // 画面の読み込み中に渡された招待は、読み込み後の hello でスナップショットの後に送り直す。
    runtime_->show_invite("ABCDE-11111");
    runtime_->show_invite("ABCDE-22222");
    take_ui_messages();
    send_ui(cp::Hello{});
    const auto messages = take_ui_messages();
    ASSERT_FALSE(messages.empty());
    EXPECT_TRUE(std::holds_alternative<cp::ClientSnapshotEvent>(messages.front()));
    EXPECT_EQ(std::get<cp::InviteReceived>(messages.back()).invite, "ABCDE-22222");
}

TEST_F(ClientRuntimeTest, HelloSendsNoInviteWhenNoneWasForwarded) {
    send_ui(cp::Hello{});
    for (const auto& m : take_ui_messages()) {
        EXPECT_FALSE(std::holds_alternative<cp::InviteReceived>(m));
    }
}

TEST_F(ClientRuntimeTest, OpensSavedInputDeviceOnStart) {
    EXPECT_EQ(inputs_.opened, std::vector<std::string>{"mic-1"});
    EXPECT_FALSE(runtime_->in_session());
}

TEST_F(ClientRuntimeTest, JoinResolvesInviteAndStartsRendezvous) {
    session::ResolvedInvite resolved;
    resolved.endpoint.host_public_key[0] = 1;
    // 招待には親機の公開鍵の指紋が要る（docs/adr/0054-invite-host-key-fingerprint.md）。
    const auto invite =
        "ABCDE-12345-" +
        session::HostKeyFingerprint::of(resolved.endpoint.host_public_key).value().normalized();

    send_ui(cp::Hello{});
    const auto snapshot = latest_snapshot().value();
    send_ui(cp::DiscreteCommand{.request_id = "r1",
                                .entity_id = snapshot.entity_id,
                                .expected_revision = snapshot.revision,
                                .body = cp::Join{.invite = invite}});
    ASSERT_EQ(rendezvous_.resolutions().size(), 1U);
    EXPECT_TRUE(runtime_->in_session());

    ASSERT_TRUE(invites_.push(rendezvous_.resolutions()[0], resolved));
    clock_.advance(10ms);
    runtime_->poll();  // 解決の結果を session へ渡し、HostLink::connect() が呼ばれる
    runtime_->poll();  // 接続の要求を反映して、ランデブーサーバーへ登録する

    EXPECT_GE(endpoint_.count_to(kServer), 1U);
}

TEST_F(ClientRuntimeTest, PublishesInputMeterPeriodically) {
    std::vector<float> block(128, 0.5F);
    inputs_.last->capture(block);
    clock_.advance(kMeterInterval);
    runtime_->poll();

    bool found = false;
    for (const auto& m : take_ui_messages()) {
        if (const auto* meters = std::get_if<cp::Meters>(&m)) {
            ASSERT_EQ(meters->levels.size(), 1U);
            ASSERT_TRUE(meters->levels[0].peak_db);
            EXPECT_NEAR(*meters->levels[0].peak_db, -6.02, 0.01);
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(ClientRuntimeTest, RefreshesDevicesWhenInputIsUnplugged) {
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput, {});
    inputs_.last->simulate_device_lost();
    runtime_->poll();

    send_ui(cp::Hello{});
    const auto snapshot = latest_snapshot().value();
    EXPECT_TRUE(snapshot.input_devices.empty());
    EXPECT_TRUE(snapshot.input_missing);
}

// 抜去の通知を処理した後も入力の一覧を数え直し、選んでいたマイクが戻ったら、同じマイクを
// 開き直す。送信ミュートは変えない。
TEST_F(ClientRuntimeTest, ReopensTheSelectedMicrophoneWhenItIsPluggedBackIn) {
    ASSERT_EQ(inputs_.opened.size(), 1U);
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput, {});
    inputs_.last->simulate_device_lost();
    runtime_->poll();
    ASSERT_TRUE(latest_snapshot().value().input_missing);

    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();

    ASSERT_EQ(inputs_.opened.size(), 2U);
    EXPECT_EQ(inputs_.opened.back(), "mic-1");
    EXPECT_TRUE(inputs_.last->is_started());
    send_ui(cp::Hello{});
    const auto snapshot = latest_snapshot().value();
    ASSERT_EQ(snapshot.input_devices.size(), 1U);
    EXPECT_EQ(snapshot.selected_input_id, "mic-1");
    EXPECT_FALSE(snapshot.input_missing);
    EXPECT_TRUE(snapshot.send_muted);
}

// 抜けたのが選んでいないマイクなら、一覧に戻っても開かない。
TEST_F(ClientRuntimeTest, DoesNotOpenAnUnselectedMicrophoneWhenItIsPluggedBackIn) {
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"},
                          audio_core::AudioDeviceInfo{.id = "mic-2", .name = "Mic 2"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"},
                          audio_core::AudioDeviceInfo{.id = "mic-2", .name = "Mic 2"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();

    EXPECT_EQ(inputs_.opened.size(), 1U);
    EXPECT_EQ(latest_snapshot().value().selected_input_id, "mic-1");
}

// 起動した後につないだデバイスも、抜去の通知を待たずに一覧へ出す。
TEST_F(ClientRuntimeTest, ListsAnInputDeviceConnectedAfterStart) {
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"},
                          audio_core::AudioDeviceInfo{.id = "mic-2", .name = "Mic 2"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();

    const auto snapshot = latest_snapshot().value();
    ASSERT_EQ(snapshot.input_devices.size(), 2U);
    EXPECT_EQ(snapshot.input_devices[1].id, "mic-2");
    EXPECT_EQ(snapshot.selected_input_id, "mic-1");  // 選択は変えない
}

// 選んでいないデバイスを抜き差ししても、選んだマイクはそのまま使い続ける。
TEST_F(ClientRuntimeTest, UnpluggingAnotherDeviceKeepsTheSelectedMicrophone) {
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"},
                          audio_core::AudioDeviceInfo{.id = "mic-2", .name = "Mic 2"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    devices_.set_devices(audio_core::AudioDeviceDirection::kInput,
                         {audio_core::AudioDeviceInfo{.id = "mic-1", .name = "Mic 1"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();

    const auto snapshot = latest_snapshot().value();
    ASSERT_EQ(snapshot.input_devices.size(), 1U);
    EXPECT_FALSE(snapshot.input_missing);
    EXPECT_EQ(inputs_.opened.size(), 1U);
    EXPECT_TRUE(inputs_.last->is_started());
}

// 一覧が変わらなければ、UI へ同じ状態を送り直さない。
TEST_F(ClientRuntimeTest, DoesNotPublishWhenTheInputListIsUnchanged) {
    static_cast<void>(take_ui_messages());
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    for (const auto& m : take_ui_messages()) {
        EXPECT_FALSE(std::holds_alternative<cp::ClientUpdated>(m));
    }
}

TEST_F(ClientRuntimeTest, OpensTheSelectedReturnOutputAndReportsItsLoss) {
    send_ui(cp::Hello{});
    auto snapshot = latest_snapshot().value();
    ASSERT_EQ(snapshot.output_devices.size(), 1U);
    send_ui(cp::DiscreteCommand{.request_id = "r1",
                                .entity_id = snapshot.entity_id,
                                .expected_revision = snapshot.revision,
                                .body = cp::SelectOutput{.device_id = "spk-1"}});
    ASSERT_NE(outputs_.last, nullptr);
    EXPECT_TRUE(outputs_.last->is_started());
    EXPECT_EQ(settings_.client()->output_device_id, "spk-1");

    devices_.set_devices(audio_core::AudioDeviceDirection::kOutput, {});
    outputs_.last->simulate_device_lost();
    runtime_->poll();
    snapshot = latest_snapshot().value();
    EXPECT_EQ(snapshot.selected_output_id, "spk-1");
    EXPECT_TRUE(snapshot.output_missing);
    EXPECT_TRUE(snapshot.output_devices.empty());
}

TEST_F(ClientRuntimeTest, SelectsMidiInputAndWakesTheControlThreadOnlyWhenUnmuted) {
    send_ui(cp::Hello{});
    auto snapshot = latest_snapshot().value();
    ASSERT_EQ(snapshot.midi_inputs.size(), 1U);
    send_ui(cp::DiscreteCommand{.request_id = "r1",
                                .entity_id = snapshot.entity_id,
                                .expected_revision = snapshot.revision,
                                .body = cp::SelectMidiInput{.device_id = "kb-1"}});
    ASSERT_NE(midi_input_, nullptr);
    EXPECT_TRUE(midi_input_->started());
    EXPECT_EQ(settings_.client()->midi_input_id, "kb-1");
    audio_core::TimestampedMidiMessage note;
    note.data = {0x90, 60, 100};
    note.size = 3;
    // 初期ミュート: 送信ミュート中の打鍵では、コントロールスレッドを起こさない。
    midi_input_->receive(note);
    EXPECT_EQ(midi_wakeups_, 0);
    snapshot = latest_snapshot().value();
    send_ui(cp::DiscreteCommand{.request_id = "r2",
                                .entity_id = snapshot.entity_id,
                                .expected_revision = snapshot.revision,
                                .body = cp::SetSendMute{.muted = false}});
    midi_input_->receive(note);
    EXPECT_EQ(midi_wakeups_, 1);
    runtime_->flush_midi();  // 接続がないので送らない（落とさずに終わる）
}

TEST_F(ClientRuntimeTest, OpensTheSavedMidiInputAndReportsItsLoss) {
    settings_.client()->midi_input_id = "kb-1";
    // 保存した機器は、起動し直したときに開く。
    runtime_.reset();
    runtime_ = ClientRuntime::create(
                   ClientRuntime::Ports{
                       .ui_channel = channel_,
                       .endpoint = endpoint_,
                       .router = router_,
                       .inbox = inbox_,
                       .path = path_,
                       .returns = *returns_,
                       .environment = environment_,
                       .devices = devices_,
                       .inputs = inputs_,
                       .app_audio = app_audio_,
                       .outputs = outputs_,
                       .midi_devices = midi_devices_,
                       .midi_inputs =
                           [this](const std::string& id) {
                               midi_opened_.push_back(id);
                               auto input = std::make_unique<audio_core::FakeMidiInput>();
                               midi_input_ = input.get();
                               return std::unique_ptr<audio_core::MidiInput>(std::move(input));
                           },
                       .midi_wakeup = {},
                       .rendezvous = rendezvous_,
                       .invites = invites_,
                       .settings = settings_,
                       .random = random_,
                       .clock = clock_,
                       .logger = logger_},
                   ClientRuntime::Config{.rendezvous_host = "rendezvous.example",
                                         .rendezvous_port = kRendezvousUdpPort,
                                         .encoder = {}})
                   .value();
    midi_opened_.clear();
    runtime_->start();
    ASSERT_EQ(midi_opened_, std::vector<std::string>{"kb-1"});
    ASSERT_TRUE(midi_input_->started());
    send_ui(cp::Hello{});
    EXPECT_EQ(latest_snapshot().value().selected_midi_input_id, "kb-1");

    midi_input_->simulate_device_lost();
    runtime_->poll();
    auto snapshot = latest_snapshot().value();
    EXPECT_EQ(snapshot.selected_midi_input_id, "kb-1");
    EXPECT_TRUE(snapshot.midi_input_missing);

    // 一覧から消えて戻ったら、同じ機器を開き直す。
    midi_devices_.set_devices({});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    midi_devices_.set_devices({audio_core::MidiDeviceInfo{.id = "kb-1", .name = "Keyboard"}});
    clock_.advance(kInputDeviceScanInterval);
    runtime_->poll();
    snapshot = latest_snapshot().value();
    EXPECT_FALSE(snapshot.midi_input_missing);
    EXPECT_EQ(midi_opened_.size(), 2U);
}

}  // namespace
}  // namespace vocroz::client
