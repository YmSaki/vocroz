// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機のセッション管理のテスト。
// 初期ミュート、招待の解決から接続まで、再接続トークンによる同じストリップへの復帰、
// 入力デバイスの欠落、返送の出力デバイスと MIDI 機器の選択と抜去を、ポートのフェイクで OS
// なしに確かめる。

#include "vocroz/session/client_session.h"

#include <chrono>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_capture_control.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_host_link.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_midi_send_control.h"
#include "fakes/fake_output_device_control.h"
#include "fakes/fake_rendezvous_client.h"
#include "fakes/fake_settings_store.h"
#include "fakes/fake_ui_event_sink.h"
#include "wire/peer_message_codec.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ClientState;
using cp::ErrorCode;
using namespace std::chrono_literals;

class ClientSessionTest : public ::testing::Test {
protected:
    ClientSessionTest() {
        resolved_.endpoint.host_public_key.fill(0xAB);
        resolved_.endpoint.rendezvous_id.fill(0x11);
        resolved_.invite_token.fill(0x22);
    }

    // 親機の公開鍵（resolved_ の鍵）の指紋を付けた招待。
    [[nodiscard]] std::string invite_text() const {
        return "ABCDE-12345-" +
               HostKeyFingerprint::of(resolved_.endpoint.host_public_key).value().normalized();
    }

    static std::string lowercase(std::string text) {
        for (auto& c : text) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return text;
    }

    ClientSession& session() {
        if (!session_) {
            session_.emplace(ClientSession::Ports{ui_, capture_, link_, outputs_, midi_,
                                                  rendezvous_, settings_, clock_, logger_});
            session_->start();
        }
        return *session_;
    }

    std::optional<cp::Revision> command(cp::DiscreteCommandBody body,
                                        std::optional<cp::Revision> expected = std::nullopt,
                                        const std::string& entity_id = "client") {
        const auto request_id = "r" + std::to_string(++request_number_);
        const auto revision = expected ? *expected : session().snapshot().revision;
        session().handle_ui_message(cp::DiscreteCommand{request_id, entity_id, revision, body});
        last_reject_.reset();
        for (auto it = ui_.messages().rbegin(); it != ui_.messages().rend(); ++it) {
            if (const auto* ack = std::get_if<cp::Ack>(&*it);
                ack && ack->request_id == request_id) {
                return ack->applied_revision;
            }
            if (const auto* rej = std::get_if<cp::Reject>(&*it);
                rej && rej->request_id == request_id) {
                last_reject_ = rej->error_code;
                return std::nullopt;
            }
        }
        ADD_FAILURE() << "応答がない: " << request_id;
        return std::nullopt;
    }

    // 子機が送った T のメッセージの数。
    template <typename T>
    std::size_t sent_count_of() const {
        std::size_t count = 0;
        for (const auto& message : link_.sent()) {
            const auto decoded = wire::decode_client_to_host(message);
            if (decoded && std::holds_alternative<T>(decoded.value())) {
                ++count;
            }
        }
        return count;
    }

    ClientState state() {
        return session().snapshot().client_state;
    }

    void receive(const wire::HostToClientMessage& message) {
        session().on_link_message(wire::encode(message));
    }

    // 子機が最後に送ったメッセージ。
    std::optional<wire::ClientToHostMessage> last_sent() const {
        if (link_.sent().empty()) {
            return std::nullopt;
        }
        auto decoded = wire::decode_client_to_host(link_.sent().back());
        EXPECT_TRUE(decoded);
        return decoded ? std::optional{decoded.value()} : std::nullopt;
    }

    template <typename T>
    std::optional<T> last_sent_of() const {
        for (auto it = link_.sent().rbegin(); it != link_.sent().rend(); ++it) {
            auto decoded = wire::decode_client_to_host(*it);
            if (decoded) {
                if (const auto* m = std::get_if<T>(&decoded.value())) {
                    return *m;
                }
            }
        }
        return std::nullopt;
    }

    // 招待の解決から、承認と経路の確立までを進める。
    void join_and_connect(const ReconnectToken& token) {
        ASSERT_TRUE(command(cp::Join{invite_text()}));
        session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
        session().on_link_established();
        receive(wire::JoinPending{"日曜リハーサル"});
        receive(wire::JoinApproved{token});
        session().on_media_established();
    }

    static ReconnectToken token(std::uint8_t value) {
        ReconnectToken t{};
        t.fill(value);
        return t;
    }

    FakeUiEventSink ui_;
    FakeCaptureControl capture_;
    FakeHostLink link_;
    FakeOutputDeviceControl outputs_;
    FakeMidiSendControl midi_;
    FakeRendezvousClient rendezvous_;
    FakeSettingsStore settings_;
    common::FakeClock clock_;
    common::FakeLogger logger_;
    ResolvedInvite resolved_;
    std::optional<ClientSession> session_;
    int request_number_ = 0;
    std::optional<ErrorCode> last_reject_;
};

// --- 初期ミュートと設定 ---

TEST_F(ClientSessionTest, StartsSendMutedAndDisconnected) {
    settings_.client() = ClientSettings{"Vo 佐藤", "mic-1", -6.0};
    session();
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_EQ(capture_.input(), "mic-1");
    EXPECT_EQ(capture_.level_db(), -6.0);
    const auto s = session().snapshot();
    EXPECT_EQ(s.client_state, ClientState::kDisconnected);
    EXPECT_TRUE(s.send_muted);
    EXPECT_EQ(s.selected_input_id, "mic-1");
}

TEST_F(ClientSessionTest, StartsSendMutedWithDefaultsWhenSettingsAreCorrupted) {
    settings_.fail_loads_with(SettingsError::kCorrupted);
    session();
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_EQ(session().snapshot().selected_input_id, std::nullopt);
    EXPECT_EQ(session().snapshot().send_level_db, 0.0);
}

TEST_F(ClientSessionTest, SelectingAMicrophoneDoesNotStartSending) {
    ASSERT_TRUE(command(cp::SelectInput{"mic-2"}));
    EXPECT_EQ(capture_.input(), "mic-2");
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_TRUE(session().snapshot().send_muted);
    EXPECT_EQ(settings_.client()->selected_input_id, "mic-2");
}

// --- 参加の流れ ---

TEST_F(ClientSessionTest, JoinResolvesTheInviteConnectsAndWaitsForApproval) {
    ASSERT_TRUE(command(cp::Join{"https://vocroz.example/join#" + lowercase(invite_text())}));
    EXPECT_EQ(state(), ClientState::kResolving);
    ASSERT_EQ(rendezvous_.resolutions().size(), 1U);
    EXPECT_EQ(rendezvous_.resolutions().front().normalized(), "ABCDE12345");

    session().on_invite_resolved(rendezvous_.resolutions().front(), resolved_);
    EXPECT_EQ(state(), ClientState::kAuthenticating);
    EXPECT_EQ(link_.connected_to(), resolved_.endpoint);

    session().on_link_established();
    const auto join = last_sent_of<wire::JoinRequest>();
    ASSERT_TRUE(join);
    EXPECT_EQ(join->invite_token, resolved_.invite_token);
    EXPECT_EQ(join->reconnect_token, std::nullopt);

    receive(wire::JoinPending{"日曜リハーサル"});
    EXPECT_EQ(state(), ClientState::kWaitingApproval);
    EXPECT_EQ(session().snapshot().session_name, "日曜リハーサル");

    receive(wire::JoinApproved{token(1)});
    EXPECT_EQ(state(), ClientState::kConnecting);
    // 承認されたら、今の送信ミュートと入力の状態を親機へ伝える。
    const auto mute = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(mute);
    EXPECT_TRUE(mute->send_muted);

    session().on_media_established();
    EXPECT_EQ(state(), ClientState::kConnected);
}

TEST_F(ClientSessionTest, ConnectionProgressDoesNotAdvanceTheRevision) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    const auto revision = session().snapshot().revision;
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    receive(wire::JoinPending{"x"});
    EXPECT_EQ(session().snapshot().revision, revision);
    // 接続処理の途中でも、表示中の revision で送信ミュートを操作できる。
    EXPECT_TRUE(command(cp::SetSendMute{true}, revision));
}

TEST_F(ClientSessionTest, RejectsMalformedInvitesWithoutChangingState) {
    EXPECT_FALSE(command(cp::Join{"not an invite"}));
    EXPECT_EQ(last_reject_, ErrorCode::kInviteInvalid);
    EXPECT_EQ(state(), ClientState::kDisconnected);
    EXPECT_TRUE(rendezvous_.resolutions().empty());
}

TEST_F(ClientSessionTest, RejectsInvitesWithoutTheHostKeyFingerprint) {
    // 招待コードだけや、指紋のない旧形式の URL では親機を確かめられないので、解決もしない。
    EXPECT_FALSE(command(cp::Join{"ABCDE-12345"}));
    EXPECT_EQ(last_reject_, ErrorCode::kInviteUnverifiable);
    EXPECT_FALSE(command(cp::Join{"https://vocroz.example/join#ABCDE-12345"}));
    EXPECT_EQ(last_reject_, ErrorCode::kInviteUnverifiable);
    EXPECT_EQ(state(), ClientState::kDisconnected);
    EXPECT_TRUE(rendezvous_.resolutions().empty());
}

TEST_F(ClientSessionTest, RefusesToConnectWhenTheResolvedHostKeyDoesNotMatchTheInvite) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    // 乗っ取られたランデブーサーバーが、親機の公開鍵を自分の鍵に差し替えて返す。
    auto forged = resolved_;
    forged.endpoint.host_public_key[0] ^= 0x01;
    session().on_invite_resolved(rendezvous_.resolutions().front(), forged);

    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kHostKeyMismatch);
    EXPECT_FALSE(link_.connected_to());
    EXPECT_TRUE(link_.sent().empty());
    EXPECT_TRUE(capture_.send_muted());
}

TEST_F(ClientSessionTest, ResolutionFailureEndsInFailedWithTheCause) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(),
                                 common::make_unexpected(ErrorCode::kInviteExpired));
    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kInviteExpired);
    // FAILED からは参加し直せる。
    EXPECT_TRUE(command(cp::Join{invite_text()}));
    EXPECT_EQ(session().snapshot().failure_code, std::nullopt);
}

TEST_F(ClientSessionTest, IgnoresAResolutionForAnAbandonedJoin) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    ASSERT_TRUE(command(cp::Leave{}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    EXPECT_EQ(state(), ClientState::kDisconnected);
    EXPECT_FALSE(link_.connected_to());
}

TEST_F(ClientSessionTest, RejectionFailsWithRejected) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    receive(wire::JoinDenied{ErrorCode::kRejected});
    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kRejected);
    EXPECT_FALSE(link_.open());
}

TEST_F(ClientSessionTest, UnreachableHostFailsWithUnreachable) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_failed(ErrorCode::kUnreachable);
    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kUnreachable);
}

TEST_F(ClientSessionTest, RejectsMixerCommandsAndJoinWhileConnected) {
    EXPECT_FALSE(command(cp::SetMasterMute{false}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command(cp::SetSendMute{false}, std::nullopt, "master"));
    EXPECT_EQ(last_reject_, ErrorCode::kNotFound);
    join_and_connect(token(1));
    EXPECT_FALSE(command(cp::Join{invite_text()}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
}

// --- 送信ミュート ---

TEST_F(ClientSessionTest, UnmutingAdvancesTheEpochAndNotifiesTheHost) {
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    EXPECT_FALSE(capture_.send_muted());
    EXPECT_EQ(capture_.epoch(), 1U);
    const auto report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_FALSE(report->send_muted);
    EXPECT_EQ(report->epoch, 1U);

    ASSERT_TRUE(command(cp::SetSendMute{true}));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    EXPECT_EQ(capture_.epoch(), 2U);
}

TEST_F(ClientSessionTest, ReselectingAnInputWhileUnmutedStartsANewSegment) {
    // 入力を「なし」にしてから戻すと、キャプチャのタイムスタンプが止まっていた分だけ遅れる。
    // 世代番号を進めて、親機に再開後のフレームを新しい区間として再生させる。
    session().on_input_devices_changed({{"mic-1", "USB マイク"}, {"mic-2", "内蔵マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    ASSERT_EQ(capture_.epoch(), 1U);

    ASSERT_TRUE(command(cp::SelectInput{std::nullopt}));
    EXPECT_EQ(capture_.epoch(), 1U);  // 止めるだけなら区間は始めない
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    EXPECT_FALSE(capture_.send_muted());
    EXPECT_EQ(capture_.epoch(), 2U);
    auto report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_FALSE(report->send_muted);
    EXPECT_EQ(report->epoch, 2U);

    // 別のマイクへ変えても同じ。
    ASSERT_TRUE(command(cp::SelectInput{"mic-2"}));
    EXPECT_EQ(capture_.epoch(), 3U);
    report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->epoch, 3U);
    EXPECT_FALSE(session().snapshot().send_muted);
}

TEST_F(ClientSessionTest, ReselectingAnInputWhileMutedKeepsTheEpochUntilUnmuted) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    ASSERT_TRUE(command(cp::SetSendMute{true}));
    const auto reports = sent_count_of<wire::SendMuteReport>();

    ASSERT_TRUE(command(cp::SelectInput{std::nullopt}));
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_EQ(capture_.epoch(), 1U);
    EXPECT_EQ(sent_count_of<wire::SendMuteReport>(), reports);  // 送らないので知らせない

    // 解除で世代番号が進むので、再開後のフレームは新しい区間になる。
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    EXPECT_EQ(capture_.epoch(), 2U);
}

TEST_F(ClientSessionTest, CaptureRestartedByItselfStartsANewSegmentOnlyWhileUnmuted) {
    join_and_connect(token(1));
    session().on_capture_restarted();
    EXPECT_EQ(capture_.epoch(), 0U);  // ミュート中は何もしない
    EXPECT_TRUE(capture_.send_muted());

    ASSERT_TRUE(command(cp::SetSendMute{false}));
    session().on_capture_restarted();
    EXPECT_FALSE(capture_.send_muted());
    EXPECT_EQ(capture_.epoch(), 2U);
    const auto report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_FALSE(report->send_muted);
    EXPECT_EQ(report->epoch, 2U);
}

TEST_F(ClientSessionTest, JoiningAgainStartsSendMuted) {
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    ASSERT_TRUE(command(cp::Leave{}));
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_TRUE(session().snapshot().send_muted);
    EXPECT_TRUE(std::holds_alternative<wire::LeaveNotice>(*last_sent()));
}

TEST_F(ClientSessionTest, AppliesTheSendLevelOfAReopenedUiWhoseSeqRestartsFromOne) {
    // 画面を読み込み直すと seq は 1 から数え直す。送り元が変われば前の画面の seq と比べない。
    session().handle_ui_message(cp::SetGain{"client", 20, -6.0, "r-old"});
    session().handle_ui_message(cp::Hello{});
    session().handle_ui_message(cp::SetGain{"client", 1, -30.0, "r-new"});
    EXPECT_EQ(capture_.level_db(), -30.0);
    const auto ack = ui_.last<cp::GainAck>();
    ASSERT_TRUE(ack);
    EXPECT_EQ(ack->origin, "r-new");
}

TEST_F(ClientSessionTest, SendLevelIsClampedAndDoesNotAdvanceTheRevision) {
    const auto revision = session().snapshot().revision;
    session().handle_ui_message(cp::SetGain{"client", 1, 20.0});
    EXPECT_EQ(capture_.level_db(), 12.0);
    session().handle_ui_message(cp::SetGain{"client", 2, std::nullopt});
    EXPECT_EQ(capture_.level_db(), -60.0);
    session().handle_ui_message(cp::SetGain{"client", 1, 0.0});
    EXPECT_EQ(capture_.level_db(), -60.0);
    EXPECT_EQ(session().snapshot().revision, revision);
    EXPECT_EQ(ui_.all<cp::GainAck>().size(), 2U);
}

// --- 入力の構成（docs/adr/0035-client-input-expansion.md） ---

TEST_F(ClientSessionTest, StartsWithAMonoMicrophoneAndNoAppAudio) {
    session();
    ASSERT_EQ(capture_.streams().size(), 1U);
    EXPECT_EQ(capture_.streams()[0], (InputStream{0, cp::InputSourceKind::kMicrophone, 1}));
    EXPECT_EQ(session().snapshot().input_channels, 1);
    EXPECT_FALSE(session().snapshot().app_audio);
}

TEST_F(ClientSessionTest, RestoresTheSavedChannelCountButNotTheAppAudio) {
    ClientSettings saved{"Vo", "mic-1", 0.0};
    saved.input_channels = 2;
    settings_.client() = saved;
    session();
    EXPECT_EQ(session().snapshot().input_channels, 2);
    EXPECT_EQ(capture_.streams(),
              (std::vector<InputStream>{{0, cp::InputSourceKind::kMicrophone, 2}}));
}

TEST_F(ClientSessionTest, DeclaresTheInputsRightAfterTheJoinRequest) {
    ASSERT_TRUE(command(cp::SetInputChannels{2}));
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    ASSERT_GE(link_.sent().size(), 2U);
    const auto request = wire::decode_client_to_host(link_.sent()[link_.sent().size() - 2]).value();
    EXPECT_TRUE(std::holds_alternative<wire::JoinRequest>(request));
    const auto sent = last_sent();
    ASSERT_TRUE(sent);
    const auto* report = std::get_if<wire::StreamsReport>(&*sent);
    ASSERT_NE(report, nullptr);
    EXPECT_EQ(report->streams,
              (std::vector<InputStream>{{0, cp::InputSourceKind::kMicrophone, 2}}));
}

TEST_F(ClientSessionTest, SwitchingToStereoReportsTheInputsAndSavesTheChannelCount) {
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    const auto revision = session().snapshot().revision;
    const auto applied = command(cp::SetInputChannels{2});
    ASSERT_TRUE(applied);
    EXPECT_GT(*applied, revision);
    EXPECT_EQ(capture_.streams(),
              (std::vector<InputStream>{{0, cp::InputSourceKind::kMicrophone, 2}}));
    const auto sent = last_sent();
    ASSERT_TRUE(sent);
    const auto* report = std::get_if<wire::StreamsReport>(&*sent);
    ASSERT_NE(report, nullptr);
    EXPECT_EQ(report->streams, capture_.streams());
    EXPECT_EQ(settings_.client()->input_channels, 2);
    // 送信ミュートはそのまま。親機では作り直したストリップがチャンネルミュートで始まる。
    EXPECT_FALSE(capture_.send_muted());
}

TEST_F(ClientSessionTest, AppAudioAddsAStereoStreamWithoutBeingSaved) {
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetAppAudio{true}));
    const std::vector<InputStream> expected{
        {0, cp::InputSourceKind::kMicrophone, 1},
        {1, cp::InputSourceKind::kApplicationAudio, 2},
    };
    EXPECT_EQ(capture_.streams(), expected);
    EXPECT_EQ(last_sent_of<wire::StreamsReport>()->streams, expected);
    EXPECT_TRUE(session().snapshot().app_audio);

    ASSERT_TRUE(command(cp::SetAppAudio{false}));
    EXPECT_EQ(capture_.streams().size(), 1U);
    EXPECT_EQ(last_sent_of<wire::StreamsReport>()->streams.size(), 1U);
}

TEST_F(ClientSessionTest, ChangingInputsWhileDisconnectedSendsNothing) {
    ASSERT_TRUE(command(cp::SetAppAudio{true}));
    ASSERT_TRUE(command(cp::SetInputChannels{2}));
    EXPECT_TRUE(link_.sent().empty());
    EXPECT_EQ(capture_.streams().size(), 2U);
}

TEST_F(ClientSessionTest, ReconnectingDeclaresTheInputsAgain) {
    join_and_connect(token(1));
    ASSERT_TRUE(command(cp::SetAppAudio{true}));
    session().on_link_lost();
    link_.clear_sent();
    session().on_link_established();
    receive(wire::JoinApproved{token(1)});
    const auto report = last_sent_of<wire::StreamsReport>();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->streams.size(), 2U);
}

// --- 再接続（AT-A05 のドメイン部分） ---

TEST_F(ClientSessionTest, LinkLossReconnectsWithTheTokenToTheSameStrip) {
    join_and_connect(token(7));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    session().on_link_lost();
    EXPECT_EQ(state(), ClientState::kReconnecting);
    EXPECT_EQ(link_.reconnect_count(), 1);

    link_.clear_sent();
    session().on_link_established();
    const auto request = last_sent_of<wire::ReconnectRequest>();
    ASSERT_TRUE(request);
    EXPECT_EQ(request->reconnect_token, token(7));

    receive(wire::JoinApproved{token(7)});
    EXPECT_EQ(state(), ClientState::kConnected);
    // 復帰したら、解除済みの送信ミュートを親機へ伝え直す。
    const auto report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_FALSE(report->send_muted);
}

TEST_F(ClientSessionTest, ResumedLinkReturnsToConnected) {
    join_and_connect(token(7));
    session().on_link_lost();
    session().on_link_resumed();
    EXPECT_EQ(state(), ClientState::kConnected);
}

TEST_F(ClientSessionTest, GivesUpAfterTheGracePeriodButKeepsTheTokenForRejoining) {
    join_and_connect(token(7));
    session().on_link_lost();
    clock_.advance(119s);
    session().tick();
    EXPECT_EQ(state(), ClientState::kReconnecting);
    clock_.advance(1s);
    session().tick();
    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kReconnectTimeout);
    EXPECT_FALSE(link_.open());

    // 同じ親機の招待で参加し直すと、トークンを添えて LOST のストリップへ戻る。
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    const auto join = last_sent_of<wire::JoinRequest>();
    ASSERT_TRUE(join);
    EXPECT_EQ(join->reconnect_token, token(7));
    receive(wire::JoinApproved{token(7)});
    EXPECT_EQ(state(), ClientState::kConnecting);
}

TEST_F(ClientSessionTest, DoesNotOfferTheTokenToADifferentHost) {
    join_and_connect(token(7));
    ASSERT_TRUE(command(cp::Leave{}));
    resolved_.endpoint.host_public_key.fill(0xCD);
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    EXPECT_EQ(last_sent_of<wire::JoinRequest>()->reconnect_token, std::nullopt);
}

TEST_F(ClientSessionTest, LinkLossBeforeApprovalFailsAsUnreachable) {
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    receive(wire::JoinPending{"x"});
    session().on_link_lost();
    EXPECT_EQ(state(), ClientState::kFailed);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kUnreachable);
    EXPECT_EQ(link_.reconnect_count(), 0);
}

TEST_F(ClientSessionTest, SessionEndReturnsToDisconnectedWithTheReasonAndDropsTheToken) {
    join_and_connect(token(7));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    receive(wire::SessionEndedNotice{});
    EXPECT_EQ(state(), ClientState::kDisconnected);
    EXPECT_EQ(session().snapshot().failure_code, ErrorCode::kSessionEnded);
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_FALSE(link_.open());

    ASSERT_TRUE(command(cp::Join{invite_text()}));
    session().on_invite_resolved(parse_invite_code("ABCDE12345").value(), resolved_);
    session().on_link_established();
    EXPECT_EQ(last_sent_of<wire::JoinRequest>()->reconnect_token, std::nullopt);
}

TEST_F(ClientSessionTest, IgnoresMalformedOrMisdirectedMessages) {
    join_and_connect(token(7));
    const auto before = session().snapshot();
    session().on_link_message(wire::encode(wire::ClientToHostMessage{wire::LeaveNotice{}}));
    const std::vector<std::uint8_t> garbage{0x83};
    session().on_link_message(garbage);
    EXPECT_EQ(session().snapshot(), before);
}

// --- 入力デバイスの欠落 ---

TEST_F(ClientSessionTest, UnpluggedMicrophoneRaisesInputMissingWithoutChangingTheMute) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    join_and_connect(token(7));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    const auto revision = session().snapshot().revision;

    session().on_input_devices_changed({});
    const auto s = session().snapshot();
    EXPECT_TRUE(s.input_missing);
    EXPECT_FALSE(s.send_muted);
    EXPECT_EQ(s.revision, revision);  // 観測値なので revision は進めない
    EXPECT_EQ(ui_.last<cp::Notice>()->code, "input_missing");
    const auto report = last_sent_of<wire::InputReport>();
    ASSERT_TRUE(report);
    EXPECT_TRUE(report->input_missing);

    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    EXPECT_FALSE(session().snapshot().input_missing);
    EXPECT_FALSE(last_sent_of<wire::InputReport>()->input_missing);
}

// 選んでいたマイクが一覧に戻ったら、同じマイクを開き直す。送信を解除していれば、
// 開き直した後に送信の世代を進め、親機に新しい区間として受け取らせる。
TEST_F(ClientSessionTest, ReopensTheSelectedMicrophoneWhenItComesBack) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    join_and_connect(token(7));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    session().on_input_devices_changed({});
    const auto opened = capture_.select_count();
    const auto epoch = capture_.epoch();
    const auto revision = session().snapshot().revision;

    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    EXPECT_EQ(capture_.select_count(), opened + 1);
    EXPECT_EQ(capture_.input(), "mic-1");
    EXPECT_FALSE(capture_.send_muted());  // 送信ミュートは変えない
    EXPECT_EQ(capture_.epoch(), epoch + 1);
    const auto report = last_sent_of<wire::SendMuteReport>();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->epoch, epoch + 1);
    EXPECT_EQ(session().snapshot().revision, revision);  // 観測値なので revision は進めない
}

// 送信ミュート中に戻ったときも開き直すが、送信の世代は進めない（解除のときに進む）。
TEST_F(ClientSessionTest, ReopensTheSelectedMicrophoneWhileMutedWithoutAdvancingTheEpoch) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    session().on_input_devices_changed({});
    const auto opened = capture_.select_count();
    const auto epoch = capture_.epoch();

    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    EXPECT_EQ(capture_.select_count(), opened + 1);
    EXPECT_TRUE(capture_.send_muted());
    EXPECT_EQ(capture_.epoch(), epoch);
}

// ほかのデバイスの抜き差しでは、選んでいるマイクを開き直さない（開き直すと音が途切れる）。
TEST_F(ClientSessionTest, KeepsTheSelectedMicrophoneOpenWhenAnotherDeviceChanges) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}, {"mic-2", "内蔵マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{"mic-1"}));
    const auto opened = capture_.select_count();
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    session().on_input_devices_changed({{"mic-1", "USB マイク"}, {"mic-2", "内蔵マイク"}});
    EXPECT_EQ(capture_.select_count(), opened);
}

TEST_F(ClientSessionTest, ChoosingNoInputIsNotReportedAsMissing) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    ASSERT_TRUE(command(cp::SelectInput{std::nullopt}));
    EXPECT_FALSE(session().snapshot().input_missing);
    EXPECT_EQ(capture_.input(), std::nullopt);
}

TEST_F(ClientSessionTest, ReplaysTheFullStateToANewlyConnectedUi) {
    session().on_input_devices_changed({{"mic-1", "USB マイク"}});
    session().handle_ui_message(cp::Hello{});
    const auto snapshot = ui_.last<cp::ClientSnapshotEvent>();
    ASSERT_TRUE(snapshot);
    EXPECT_EQ(snapshot->snapshot, session().snapshot());
}

// --- 返送モニター（Minus-Me） ---

TEST_F(ClientSessionTest, StartsWithTheReturnMuted) {
    EXPECT_TRUE(session().snapshot().return_muted);
}

TEST_F(ClientSessionTest, ReturnMuteFromTheHostIsPassedToTheReceiverAndShown) {
    join_and_connect(token(7));
    const auto revision = session().snapshot().revision;
    receive(wire::ReturnMuteNotice{false, 1});
    EXPECT_FALSE(session().snapshot().return_muted);
    ASSERT_TRUE(link_.return_mute());
    EXPECT_FALSE(link_.return_mute()->muted);
    EXPECT_EQ(link_.return_mute()->epoch, 1U);
    // 親機が決めた観測値なので、子機の revision は進めない。
    EXPECT_EQ(session().snapshot().revision, revision);
    EXPECT_FALSE(ui_.last<cp::ClientUpdated>()->client.return_muted);

    receive(wire::ReturnMuteNotice{true, 1});
    EXPECT_TRUE(session().snapshot().return_muted);
    EXPECT_TRUE(link_.return_mute()->muted);
}

TEST_F(ClientSessionTest, ClientCannotUnmuteTheReturn) {
    // 子機から返送を操作するコマンドは受け付けない（解除できるのは親機だけ）。
    join_and_connect(token(7));
    EXPECT_FALSE(command(cp::SetReturnMute{false}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_TRUE(session().snapshot().return_muted);
}

TEST_F(ClientSessionTest, ReturnIsShownMutedAgainAfterTheSessionEnds) {
    join_and_connect(token(7));
    receive(wire::ReturnMuteNotice{false, 1});
    receive(wire::SessionEndedNotice{});
    EXPECT_TRUE(session().snapshot().return_muted);
}

TEST_F(ClientSessionTest, IgnoresReturnMuteOutsideASession) {
    receive(wire::ReturnMuteNotice{false, 1});
    EXPECT_TRUE(session().snapshot().return_muted);
    EXPECT_FALSE(link_.return_mute());
}

// --- 返送の出力デバイス ---

TEST_F(ClientSessionTest, StartsWithoutReturnOutputByDefault) {
    outputs_.add("spk-1", "Headphones");
    session();
    EXPECT_FALSE(outputs_.opened());
    EXPECT_EQ(session().snapshot().output_devices.size(), 1U);
    EXPECT_FALSE(session().snapshot().selected_output_id);
    EXPECT_FALSE(session().snapshot().output_missing);
}

TEST_F(ClientSessionTest, OpensTheSavedReturnOutputAtStart) {
    outputs_.add("spk-1", "Headphones");
    settings_.client() = ClientSettings{};
    settings_.client()->output_device_id = "spk-1";
    session();
    EXPECT_EQ(outputs_.opened(), "spk-1");
    EXPECT_EQ(session().snapshot().selected_output_id, "spk-1");
    EXPECT_FALSE(session().snapshot().output_missing);
}

TEST_F(ClientSessionTest, SavedReturnOutputThatIsGoneStaysSelectedAsMissing) {
    outputs_.add("spk-2", "Speakers");
    settings_.client() = ClientSettings{};
    settings_.client()->output_device_id = "spk-1";
    session();
    // ほかのデバイスへは切り替えない。
    EXPECT_FALSE(outputs_.opened());
    EXPECT_EQ(session().snapshot().selected_output_id, "spk-1");
    EXPECT_TRUE(session().snapshot().output_missing);
}

TEST_F(ClientSessionTest, SelectOutputOpensTheDeviceAndSavesIt) {
    outputs_.add("spk-1", "Headphones");
    outputs_.add("spk-2", "Speakers");
    const auto before = session().snapshot().revision;
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    ASSERT_TRUE(command(cp::SelectOutput{"spk-2"}));
    EXPECT_EQ(outputs_.opened(), "spk-2");
    EXPECT_FALSE(outputs_.opened_while_open());
    EXPECT_EQ(session().snapshot().selected_output_id, "spk-2");
    EXPECT_GT(session().snapshot().revision, before);
    EXPECT_EQ(settings_.client()->output_device_id, "spk-2");
    // 返送のミュートは親機が決めるので、出力を選んでも変わらない。
    EXPECT_TRUE(session().snapshot().return_muted);
}

TEST_F(ClientSessionTest, SelectOutputNoneClosesTheDevice) {
    outputs_.add("spk-1", "Headphones");
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    ASSERT_TRUE(command(cp::SelectOutput{std::nullopt}));
    EXPECT_FALSE(outputs_.opened());
    EXPECT_FALSE(session().snapshot().selected_output_id);
    EXPECT_FALSE(settings_.client()->output_device_id);
}

TEST_F(ClientSessionTest, SelectOutputThatCannotOpenIsRejectedWithoutFallback) {
    outputs_.add("spk-1", "Headphones");
    outputs_.add("spk-2", "Speakers");
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    outputs_.fail_opens();
    EXPECT_FALSE(command(cp::SelectOutput{"spk-2"}));
    EXPECT_EQ(last_reject_, ErrorCode::kDeviceUnavailable);
    EXPECT_FALSE(outputs_.opened());
    EXPECT_EQ(session().snapshot().selected_output_id, "spk-2");
    EXPECT_TRUE(session().snapshot().output_missing);
    // 保存した選択は、開けたデバイスのまま残す。
    EXPECT_EQ(settings_.client()->output_device_id, "spk-1");
}

TEST_F(ClientSessionTest, LostReturnOutputKeepsTheIdAndWarnsOnce) {
    outputs_.add("spk-1", "Headphones");
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    const auto revision = session().snapshot().revision;
    outputs_.remove("spk-1");
    session().on_output_device_lost();
    session().on_output_device_lost();
    EXPECT_FALSE(outputs_.opened());
    EXPECT_EQ(session().snapshot().selected_output_id, "spk-1");
    EXPECT_TRUE(session().snapshot().output_missing);
    EXPECT_TRUE(session().snapshot().output_devices.empty());
    // 観測値なので revision は進めない。
    EXPECT_EQ(session().snapshot().revision, revision);
    int warnings = 0;
    for (const auto& m : ui_.messages()) {
        if (const auto* n = std::get_if<cp::Notice>(&m); n && n->code == "return_output_lost") {
            ++warnings;
        }
    }
    EXPECT_EQ(warnings, 1);
}

TEST_F(ClientSessionTest, ReselectingTheLostReturnOutputOpensItAgain) {
    outputs_.add("spk-1", "Headphones");
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    session().on_output_device_lost();
    ASSERT_TRUE(command(cp::SelectOutput{"spk-1"}));
    EXPECT_EQ(outputs_.opened(), "spk-1");
    EXPECT_FALSE(session().snapshot().output_missing);
}

// --- 親機へ送る MIDI 機器 ---

int notice_count(const FakeUiEventSink& ui, const std::string& code) {
    int count = 0;
    for (const auto& m : ui.messages()) {
        if (const auto* n = std::get_if<cp::Notice>(&m); n && n->code == code) {
            ++count;
        }
    }
    return count;
}

TEST_F(ClientSessionTest, StartsWithoutMidiInputAndMidiSendMuted) {
    midi_.add("kb-1", "Keyboard");
    session();
    EXPECT_FALSE(midi_.opened());
    EXPECT_TRUE(midi_.muted());
    EXPECT_EQ(session().snapshot().midi_inputs.size(), 1U);
    EXPECT_FALSE(session().snapshot().selected_midi_input_id);
    EXPECT_FALSE(session().snapshot().midi_input_missing);
}

TEST_F(ClientSessionTest, OpensTheSavedMidiInputAtStartButKeepsItMuted) {
    // 初期ミュート: 保存した機器は開くが、送信ミュートを解くまで MIDI は送らない。
    midi_.add("kb-1", "Keyboard");
    settings_.client() = ClientSettings{};
    settings_.client()->midi_input_id = "kb-1";
    session();
    EXPECT_EQ(midi_.opened(), "kb-1");
    EXPECT_TRUE(midi_.muted());
    EXPECT_EQ(session().snapshot().selected_midi_input_id, "kb-1");
    EXPECT_FALSE(session().snapshot().midi_input_missing);
}

TEST_F(ClientSessionTest, SavedMidiInputThatIsGoneStaysSelectedAsMissing) {
    midi_.add("kb-2", "Pads");
    settings_.client() = ClientSettings{};
    settings_.client()->midi_input_id = "kb-1";
    session();
    // ほかの機器へは切り替えない。
    EXPECT_FALSE(midi_.opened());
    EXPECT_EQ(session().snapshot().selected_midi_input_id, "kb-1");
    EXPECT_TRUE(session().snapshot().midi_input_missing);
}

TEST_F(ClientSessionTest, MidiFollowsTheSendMute) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    // 機器を選んでも送信ミュートは変わらない。
    EXPECT_TRUE(midi_.muted());
    EXPECT_TRUE(session().snapshot().send_muted);
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    EXPECT_FALSE(midi_.muted());
    ASSERT_TRUE(command(cp::SetSendMute{true}));
    EXPECT_TRUE(midi_.muted());
}

TEST_F(ClientSessionTest, JoiningAgainMutesMidi) {
    // 初期ミュート: 新しく参加するときは、MIDI も送信ミュートから始める。
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    ASSERT_TRUE(command(cp::Join{invite_text()}));
    EXPECT_TRUE(midi_.muted());
    EXPECT_EQ(midi_.opened(), "kb-1");
}

TEST_F(ClientSessionTest, SelectMidiInputOpensTheDeviceAndSavesIt) {
    midi_.add("kb-1", "Keyboard");
    midi_.add("kb-2", "Pads");
    const auto before = session().snapshot().revision;
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-2"}));
    EXPECT_EQ(midi_.opened(), "kb-2");
    // 前の機器を閉じてから開く（閉じるときに親機の音を止める）。
    EXPECT_EQ(midi_.close_count(), 1);
    EXPECT_EQ(session().snapshot().selected_midi_input_id, "kb-2");
    EXPECT_GT(session().snapshot().revision, before);
    EXPECT_EQ(settings_.client()->midi_input_id, "kb-2");
}

TEST_F(ClientSessionTest, SelectingTheSameMidiInputDoesNotReopenIt) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    // 開き直すと演奏中の音が止まるので、同じ機器は開き直さない。
    EXPECT_EQ(midi_.open_count(), 1);
}

TEST_F(ClientSessionTest, SelectMidiInputNoneClosesTheDevice) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    ASSERT_TRUE(command(cp::SelectMidiInput{std::nullopt}));
    EXPECT_FALSE(midi_.opened());
    EXPECT_FALSE(session().snapshot().selected_midi_input_id);
    EXPECT_FALSE(session().snapshot().midi_input_missing);
    EXPECT_FALSE(settings_.client()->midi_input_id);
}

TEST_F(ClientSessionTest, SelectMidiInputThatCannotOpenIsRejectedWithoutFallback) {
    midi_.add("kb-1", "Keyboard");
    midi_.add("kb-2", "Pads");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    midi_.fail_opens(true);
    EXPECT_FALSE(command(cp::SelectMidiInput{"kb-2"}));
    EXPECT_EQ(last_reject_, ErrorCode::kDeviceUnavailable);
    EXPECT_FALSE(midi_.opened());
    EXPECT_EQ(session().snapshot().selected_midi_input_id, "kb-2");
    EXPECT_TRUE(session().snapshot().midi_input_missing);
    // 保存した選択は、開けた機器のまま残す。
    EXPECT_EQ(settings_.client()->midi_input_id, "kb-1");
}

TEST_F(ClientSessionTest, LostMidiInputKeepsTheIdAndWarnsOnce) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    const auto revision = session().snapshot().revision;
    session().on_midi_input_lost();
    midi_.remove("kb-1");
    session().refresh_midi_inputs();
    session().on_midi_input_lost();
    EXPECT_FALSE(midi_.opened());
    EXPECT_EQ(session().snapshot().selected_midi_input_id, "kb-1");
    EXPECT_TRUE(session().snapshot().midi_input_missing);
    EXPECT_TRUE(session().snapshot().midi_inputs.empty());
    // 観測値なので revision は進めない。
    EXPECT_EQ(session().snapshot().revision, revision);
    EXPECT_EQ(notice_count(ui_, "midi_input_lost"), 1);
}

TEST_F(ClientSessionTest, MidiInputRemovedFromListBeforeLossNoticeIsClosed) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    midi_.remove("kb-1");
    session().refresh_midi_inputs();
    EXPECT_FALSE(midi_.opened());
    EXPECT_TRUE(session().snapshot().midi_input_missing);
    EXPECT_EQ(notice_count(ui_, "midi_input_lost"), 1);
}

TEST_F(ClientSessionTest, RepluggedMidiInputIsReopenedWithoutChangingTheSendMute) {
    midi_.add("kb-1", "Keyboard");
    ASSERT_TRUE(command(cp::SelectMidiInput{"kb-1"}));
    ASSERT_TRUE(command(cp::SetSendMute{false}));
    session().on_midi_input_lost();
    midi_.remove("kb-1");
    session().refresh_midi_inputs();
    midi_.add("kb-2", "Pads");
    session().refresh_midi_inputs();
    // ほかの機器へは切り替えない。
    EXPECT_FALSE(midi_.opened());
    midi_.add("kb-1", "Keyboard");
    session().refresh_midi_inputs();
    EXPECT_EQ(midi_.opened(), "kb-1");
    EXPECT_FALSE(session().snapshot().midi_input_missing);
    EXPECT_FALSE(midi_.muted());
}

TEST_F(ClientSessionTest, MidiInputThatCannotBeOpenedIsNotRetriedUntilTheListChanges) {
    // ほかのアプリが使っている機器を、数え直しのたびに開こうとしない。
    midi_.add("kb-1", "Keyboard");
    midi_.fail_opens(true);
    settings_.client() = ClientSettings{};
    settings_.client()->midi_input_id = "kb-1";
    session();
    EXPECT_TRUE(session().snapshot().midi_input_missing);
    const int opens = midi_.open_count();
    session().refresh_midi_inputs();
    session().refresh_midi_inputs();
    EXPECT_EQ(midi_.open_count(), opens);
}

TEST_F(ClientSessionTest, MidiInputListIsTrimmedForTheUi) {
    midi_.add("", "No id");
    midi_.add("kb-1", "Keyboard");
    session();
    ASSERT_EQ(session().snapshot().midi_inputs.size(), 1U);
    EXPECT_EQ(session().snapshot().midi_inputs[0].id, "kb-1");
}

}  // namespace
}  // namespace vocroz::session
