// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッションの映像の番組（docs/adr/0046-video-architecture.md）の単体テスト。
// ソースとシーンの追加、変更、削除と revision、番組のシーンの切り替え（スタジオモード）、
// レイヤーの配置のドラッグ（seq の後勝ちで revision を進めない）、ソースの喪失（観測値で
// revision を進めず、ほかの対象へ切り替えない）、対象の entity の認可、保存と復元を確かめる。

#include <optional>
#include <string>
#include <utility>
#include <variant>

#include <gtest/gtest.h>

#include "vocroz/session/host_session.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_external_output_control.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_media_library.h"
#include "fakes/fake_media_player_control.h"
#include "fakes/fake_midi_input_control.h"
#include "fakes/fake_mixer_control.h"
#include "fakes/fake_output_device_control.h"
#include "fakes/fake_peer_link.h"
#include "fakes/fake_playout_control.h"
#include "fakes/fake_plugin_rack.h"
#include "fakes/fake_plugin_scan_control.h"
#include "fakes/fake_recorder_control.h"
#include "fakes/fake_rendezvous_client.h"
#include "fakes/fake_secret_store.h"
#include "fakes/fake_secure_random.h"
#include "fakes/fake_settings_store.h"
#include "fakes/fake_ui_event_sink.h"
#include "fakes/fake_video_process_control.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ErrorCode;
using video::SourceStatusEvent;

cp::VideoSourceConfig display(std::string device = R"(\\.\DISPLAY1)") {
    cp::VideoSourceConfig config;
    config.name = "メイン画面";
    config.kind = cp::VideoSourceKind::kDisplay;
    config.display_device = std::move(device);
    return config;
}

cp::VideoLayer layer(std::string id, std::string source_id) {
    cp::VideoLayer l;
    l.layer_id = std::move(id);
    l.source_id = std::move(source_id);
    return l;
}

cp::VideoSceneConfig scene(std::vector<cp::VideoLayer> layers) {
    cp::VideoSceneConfig config;
    config.name = "シーン";
    config.layers = std::move(layers);
    return config;
}

class HostVideoTest : public ::testing::Test {
protected:
    HostSession& session() {
        if (!session_) {
            session_.emplace(
                HostSession::Config{},
                HostSession::Ports{ui_, mixer_, outputs_, peers_, rendezvous_, settings_, random_,
                                   clock_, logger_, playout_, external_output_, secrets_, plugins_,
                                   plugin_scan_, recorder_, media_player_, media_library_,
                                   video_process_, midi_inputs_});
            session_->start();
            session_->handle_ui_message(cp::Hello{});
        }
        return *session_;
    }

    // 最後に送られた T のうち、pred を満たすもの。
    template <typename T, typename Pred>
    std::optional<T> last(Pred pred) {
        for (auto it = ui_.messages().rbegin(); it != ui_.messages().rend(); ++it) {
            if (const auto* m = std::get_if<T>(&*it); m && pred(*m)) {
                return *m;
            }
        }
        return std::nullopt;
    }

    cp::VideoInfo video() {
        session();
        const auto updated = last<cp::VideoUpdated>([](const auto&) { return true; });
        EXPECT_TRUE(updated);
        return updated ? updated->video : cp::VideoInfo{};
    }

    std::optional<cp::VideoSource> source(const std::string& id) {
        const auto updated =
            last<cp::VideoSourceUpdated>([&id](const auto& m) { return m.source.entity_id == id; });
        return updated ? std::optional{updated->source} : std::nullopt;
    }

    std::optional<cp::VideoScene> scene_of(const std::string& id) {
        const auto updated =
            last<cp::VideoSceneUpdated>([&id](const auto& m) { return m.scene.entity_id == id; });
        return updated ? std::optional{updated->scene} : std::nullopt;
    }

    // entity の今の revision（UI が表示している値）。
    cp::Revision revision_of(const std::string& entity_id) {
        if (entity_id == "video") {
            return video().revision;
        }
        if (const auto s = source(entity_id)) {
            return s->revision;
        }
        if (const auto s = scene_of(entity_id)) {
            return s->revision;
        }
        return 0;
    }

    // 離散コマンドを送り、Ack なら revision、Reject なら std::nullopt を返す。
    std::optional<cp::Revision> command(const std::string& entity_id, cp::DiscreteCommandBody body,
                                        std::optional<cp::Revision> expected = std::nullopt) {
        session();
        const auto request_id = "r" + std::to_string(++request_number_);
        session().handle_ui_message(cp::DiscreteCommand{
            request_id, entity_id, expected.value_or(revision_of(entity_id)), std::move(body)});
        last_reject_.reset();
        if (const auto ack =
                last<cp::Ack>([&](const auto& m) { return m.request_id == request_id; })) {
            return ack->applied_revision;
        }
        if (const auto rej =
                last<cp::Reject>([&](const auto& m) { return m.request_id == request_id; })) {
            last_reject_ = rej->error_code;
            return std::nullopt;
        }
        ADD_FAILURE() << "応答がない: " << request_id;
        return std::nullopt;
    }

    // ソース 2 つ（src-a、src-b）と、両方を描くシーン（scene-1）を作る。
    void build_sample() {
        ASSERT_TRUE(command("video", cp::AddVideoSource{"src-a", display()}));
        ASSERT_TRUE(command("video", cp::AddVideoSource{"src-b", display(R"(\\.\DISPLAY2)")}));
        ASSERT_TRUE(
            command("video", cp::AddVideoScene{"scene-1", scene({layer("layer-1", "src-a"),
                                                                 layer("layer-2", "src-b")})}));
    }

    void drag(const std::string& layer_id, cp::Sequence seq, double opacity,
              std::string origin = "pv-1") {
        cp::SetVideoLayerGeometry command;
        command.entity_id = layer_id;
        command.seq = seq;
        command.geometry.opacity = opacity;
        command.origin = std::move(origin);
        session().handle_ui_message(command);
    }

    FakeUiEventSink ui_;
    FakeMixerControl mixer_;
    FakeOutputDeviceControl outputs_;
    FakePlayoutControl playout_;
    FakePeerLink peers_;
    FakeRendezvousClient rendezvous_;
    FakeSettingsStore settings_;
    FakeSecureRandom random_;
    FakeExternalOutputControl external_output_;
    FakeSecretStore secrets_;
    FakePluginRack plugins_;
    FakePluginScanControl plugin_scan_;
    FakeRecorderControl recorder_;
    FakeMediaPlayerControl media_player_;
    FakeMediaLibrary media_library_;
    FakeVideoProcessControl video_process_;
    FakeMidiInputControl midi_inputs_;
    common::FakeClock clock_;
    common::FakeLogger logger_;
    std::optional<HostSession> session_;
    int request_number_ = 0;
    std::optional<ErrorCode> last_reject_;
};

TEST_F(HostVideoTest, HelloSendsEmptyProductionWithBlackProgram) {
    const auto info = video();
    EXPECT_EQ(info.entity_id, "video");
    EXPECT_EQ(info.revision, 1U);
    EXPECT_EQ(info.canvas, cp::VideoCanvas{});
    EXPECT_EQ(info.program_scene_id, std::nullopt);
    EXPECT_TRUE(info.source_ids.empty());
    EXPECT_TRUE(info.scene_ids.empty());
}

TEST_F(HostVideoTest, AddingSourceAndSceneAdvancesVideoRevision) {
    build_sample();
    const auto info = video();
    EXPECT_EQ(info.revision, 4U);
    EXPECT_EQ(info.source_ids, (std::vector<std::string>{"src-a", "src-b"}));
    EXPECT_EQ(info.scene_ids, std::vector<std::string>{"scene-1"});
    const auto a = source("src-a");
    ASSERT_TRUE(a);
    EXPECT_EQ(a->revision, 1U);
    EXPECT_EQ(a->status, cp::VideoSourceStatus::kPending);
    EXPECT_EQ(scene_of("scene-1")->config.layers.size(), 2U);
}

TEST_F(HostVideoTest, RejectsInvalidEditsWithoutChangingState) {
    build_sample();
    EXPECT_FALSE(command("video", cp::AddVideoSource{"src-a", display()}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(
        command("video", cp::AddVideoScene{"scene-2", scene({layer("layer-9", "src-x")})}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{3840, 2160, 30}}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("video", cp::SetProgramScene{std::string{"scene-x"}}));
    EXPECT_EQ(last_reject_, ErrorCode::kNotFound);
    EXPECT_EQ(video().revision, 4U);
}

TEST_F(HostVideoTest, CommandsOnlyTargetTheirKindOfEntity) {
    build_sample();
    // ソースへのコマンドをシーンや Master に向けても、ソースのコマンドとしては扱わない。
    EXPECT_FALSE(command("scene-1", cp::SetVideoSource{display()}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("master", cp::RemoveVideoScene{}, 1));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("src-a", cp::AddVideoScene{"scene-2", scene({})}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("src-x", cp::RemoveVideoSource{}, 1));
    EXPECT_EQ(last_reject_, ErrorCode::kNotFound);
}

TEST_F(HostVideoTest, StaleRevisionIsRejected) {
    build_sample();
    EXPECT_FALSE(command("scene-1", cp::SetVideoScene{scene({})}, 0));
    EXPECT_EQ(last_reject_, ErrorCode::kRevisionConflict);
}

TEST_F(HostVideoTest, EditingSceneOffProgramIsStagingUntilSwitch) {
    build_sample();
    ASSERT_TRUE(command("video", cp::AddVideoScene{"scene-2", scene({})}));
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::string{"scene-2"}}));
    EXPECT_EQ(video().program_scene_id, "scene-2");

    // 番組に出ていない scene-1 を編集しても、番組は scene-2 のまま。
    const auto applied = command("scene-1", cp::SetVideoScene{scene({layer("layer-2", "src-b")})});
    ASSERT_TRUE(applied);
    EXPECT_EQ(*applied, 2U);
    EXPECT_EQ(video().program_scene_id, "scene-2");

    // 切り替えで一度に番組に出す。
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::string{"scene-1"}}));
    EXPECT_EQ(video().program_scene_id, "scene-1");
    // 番組に出ているシーンは削除できない。
    EXPECT_FALSE(command("scene-1", cp::RemoveVideoScene{}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    ASSERT_TRUE(command("scene-2", cp::RemoveVideoScene{}));
    EXPECT_TRUE(
        last<cp::VideoSceneRemoved>([](const auto& m) { return m.entity_id == "scene-2"; }));
    EXPECT_EQ(video().scene_ids, std::vector<std::string>{"scene-1"});
}

TEST_F(HostVideoTest, ProgramSceneStartsVideoProcessButBlackDoesNot) {
    // 編集だけでは映像のプロセスを起動しない（映像を使わない本番で GPU とメモリを使わない）。
    build_sample();
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::nullopt}));
    EXPECT_EQ(video_process_.starts(), 0);

    // 番組にシーンを出したら起動を依頼する。動いているかの判断は依頼先がする。
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::string{"scene-1"}}));
    EXPECT_EQ(video_process_.starts(), 1);

    // 拒否したコマンドでは依頼しない。
    EXPECT_FALSE(command("video", cp::SetProgramScene{std::string{"scene-x"}}));
    EXPECT_EQ(video_process_.starts(), 1);
}

TEST_F(HostVideoTest, ForwardsProgramStateToVideoProcessOnEveryChange) {
    build_sample();
    ASSERT_TRUE(video_process_.last_state);
    // 番組に出ていなければ黒い画面。ソースは番組に出ていなくても送る（取り込んでおく）。
    EXPECT_EQ(video_process_.last_state->sources.size(), 2U);
    EXPECT_FALSE(video_process_.last_state->program);

    // シーンの切り替え（スタジオモードの適用）で、番組のシーンを送る。
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::string{"scene-1"}}));
    ASSERT_TRUE(video_process_.last_state->program);
    EXPECT_EQ(video_process_.last_state->program->id, "scene-1");
    EXPECT_EQ(video_process_.last_state->program->layers.size(), 2U);

    // 番組に出ているシーンのドラッグも、そのまま番組に出す。
    const int before = video_process_.state_updates;
    drag("layer-1", 1, 0.5);
    EXPECT_EQ(video_process_.state_updates, before + 1);
    EXPECT_DOUBLE_EQ(video_process_.last_state->program->layers[0].geometry.opacity, 0.5);
}

TEST_F(HostVideoTest, PreviewSubscriptionStartsVideoProcessWithoutRevision) {
    const auto revision = video().revision;
    EXPECT_EQ(command("video", cp::SetVideoPreview{true}), revision);
    EXPECT_TRUE(video_process_.preview_enabled);
    EXPECT_EQ(video_process_.starts(), 1);
    EXPECT_EQ(video().revision, revision);

    // やめるだけなら起動を依頼しない。
    EXPECT_EQ(command("video", cp::SetVideoPreview{false}), revision);
    EXPECT_FALSE(video_process_.preview_enabled);
    EXPECT_EQ(video_process_.starts(), 1);

    // 映像の全体（"video"）だけが対象。
    build_sample();
    EXPECT_FALSE(command("src-a", cp::SetVideoPreview{true}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
}

TEST_F(HostVideoTest, RestartVideoProcessAsksForRestartWithoutRevision) {
    video_process_.set_state(cp::VideoProcessState::kFailed);
    const auto revision = video().revision;
    EXPECT_EQ(command("video", cp::RestartVideoProcess{}), revision);
    EXPECT_EQ(video_process_.restarts(), 1);
    // 自動の起動（ensure_started）ではなく、回数を数え直す起動し直しを依頼する。
    EXPECT_EQ(video_process_.starts(), 0);
    EXPECT_EQ(video().revision, revision);

    // 映像の全体（"video"）だけが対象。
    build_sample();
    EXPECT_FALSE(command("src-a", cp::RestartVideoProcess{}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_EQ(video_process_.restarts(), 1);
}

TEST_F(HostVideoTest, HelloSendsVideoProcessStateAfterProduction) {
    video_process_.set_state(cp::VideoProcessState::kFailed);
    session();
    const auto& messages = ui_.messages();
    ASSERT_FALSE(messages.empty());
    const auto* updated = std::get_if<cp::VideoProcessUpdated>(&messages.back());
    ASSERT_NE(updated, nullptr);
    EXPECT_EQ(updated->state, cp::VideoProcessState::kFailed);
}

TEST_F(HostVideoTest, RemovingSourceRemovesItsLayersAndAdvancesSceneRevision) {
    build_sample();
    ASSERT_TRUE(command("src-a", cp::RemoveVideoSource{}));
    EXPECT_TRUE(last<cp::VideoSourceRemoved>([](const auto& m) { return m.entity_id == "src-a"; }));
    const auto s = scene_of("scene-1");
    ASSERT_TRUE(s);
    EXPECT_EQ(s->revision, 2U);
    ASSERT_EQ(s->config.layers.size(), 1U);
    EXPECT_EQ(s->config.layers[0].layer_id, "layer-2");
    EXPECT_EQ(video().source_ids, std::vector<std::string>{"src-b"});
}

TEST_F(HostVideoTest, LayerDragIsLastWriterWinsWithoutRevision) {
    build_sample();
    drag("layer-2", 2, 0.5);
    auto ack = last<cp::VideoLayerGeometryAck>([](const auto&) { return true; });
    ASSERT_TRUE(ack);
    EXPECT_EQ(ack->entity_id, "layer-2");
    EXPECT_EQ(ack->seq, 2U);
    EXPECT_EQ(ack->applied_revision, 1U);
    EXPECT_EQ(ack->origin, "pv-1");
    EXPECT_DOUBLE_EQ(scene_of("scene-1")->config.layers[1].geometry.opacity, 0.5);
    EXPECT_EQ(scene_of("scene-1")->revision, 1U);

    // 同じ送り元の古い seq は捨てる。
    ui_.clear();
    drag("layer-2", 1, 0.25);
    EXPECT_TRUE(ui_.messages().empty());
    // 開き直した画面（別の送り元）は seq を 1 から数え直す。
    drag("layer-2", 1, 0.25, "pv-2");
    ack = last<cp::VideoLayerGeometryAck>([](const auto&) { return true; });
    ASSERT_TRUE(ack);
    EXPECT_EQ(ack->origin, "pv-2");

    // ドラッグの後も、表示していた revision でシーンを編集できる。
    EXPECT_TRUE(command("scene-1", cp::SetVideoScene{scene({layer("layer-1", "src-a")})}, 1));
}

TEST_F(HostVideoTest, LayerDragWithInvalidGeometryOrUnknownLayerIsDropped) {
    build_sample();
    ui_.clear();
    drag("layer-x", 1, 0.5);
    cp::SetVideoLayerGeometry bad;
    bad.entity_id = "layer-1";
    bad.seq = 1;
    bad.geometry.width = 0.0;
    bad.origin = "pv-1";
    session().handle_ui_message(bad);
    EXPECT_TRUE(ui_.messages().empty());
}

TEST_F(HostVideoTest, LostSourceIsObservedWithoutRevisionAndNotified) {
    build_sample();
    session().on_video_source_event("src-a", SourceStatusEvent::kAcquired);
    EXPECT_EQ(source("src-a")->status, cp::VideoSourceStatus::kActive);
    session().on_video_source_event("src-a", SourceStatusEvent::kLost);
    const auto lost = source("src-a");
    EXPECT_EQ(lost->status, cp::VideoSourceStatus::kLost);
    EXPECT_EQ(lost->revision, 1U);
    const auto notice =
        last<cp::Notice>([](const auto& m) { return m.code == "video_source_lost"; });
    ASSERT_TRUE(notice);
    EXPECT_EQ(notice->severity, cp::NoticeSeverity::kWarning);
    EXPECT_EQ(notice->params.at("name"), "メイン画面");

    // 行き違いに届いた古い通知では戻らない。選び直すと探し直す。
    session().on_video_source_event("src-a", SourceStatusEvent::kAcquired);
    EXPECT_EQ(source("src-a")->status, cp::VideoSourceStatus::kLost);
    ASSERT_TRUE(command("src-a", cp::SetVideoSource{display(R"(\\.\DISPLAY3)")}));
    EXPECT_EQ(source("src-a")->status, cp::VideoSourceStatus::kPending);
    EXPECT_EQ(source("src-a")->revision, 2U);
}

TEST_F(HostVideoTest, ProcessRestartResetsSourcesToPending) {
    build_sample();
    session().on_video_source_event("src-a", SourceStatusEvent::kLost);
    session().on_video_process_restarted();
    EXPECT_EQ(source("src-a")->status, cp::VideoSourceStatus::kPending);
}

TEST_F(HostVideoTest, SavesAndRestoresProductionWithoutStatus) {
    build_sample();
    ASSERT_TRUE(command("video", cp::SetProgramScene{std::string{"scene-1"}}));
    ASSERT_TRUE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{1280, 720, 60}}));
    session().on_video_source_event("src-a", SourceStatusEvent::kLost);

    ASSERT_TRUE(settings_.host());
    const SavedVideo saved = settings_.host()->video;
    EXPECT_EQ(saved.canvas, (cp::VideoCanvas{1280, 720, 60}));
    ASSERT_EQ(saved.sources.size(), 2U);
    EXPECT_EQ(saved.sources[0].id, "src-a");
    ASSERT_EQ(saved.scenes.size(), 1U);
    EXPECT_EQ(saved.program_scene_id, "scene-1");

    // 次の起動。
    session_.reset();
    ui_.clear();
    const auto info = video();
    EXPECT_EQ(info.revision, 1U);
    EXPECT_EQ(info.canvas, (cp::VideoCanvas{1280, 720, 60}));
    EXPECT_EQ(info.program_scene_id, "scene-1");
    EXPECT_EQ(info.source_ids, (std::vector<std::string>{"src-a", "src-b"}));
    // LOST は保存しないので、映像のプロセスが探し直すまで PENDING。
    EXPECT_EQ(source("src-a")->status, cp::VideoSourceStatus::kPending);
    EXPECT_EQ(scene_of("scene-1")->config, saved.scenes[0].config);
}

TEST_F(HostVideoTest, RestoreDropsBrokenItemsAndFallsBackToBlack) {
    HostSettings stored;
    stored.video.sources.push_back(SavedVideoSource{"src-a", display()});
    stored.video.scenes.push_back(
        SavedVideoScene{"scene-1", scene({layer("layer-1", "src-gone")})});
    stored.video.program_scene_id = "scene-1";
    settings_.host() = stored;

    const auto info = video();
    EXPECT_EQ(info.source_ids, std::vector<std::string>{"src-a"});
    EXPECT_TRUE(info.scene_ids.empty());
    EXPECT_EQ(info.program_scene_id, std::nullopt);
}

}  // namespace
}  // namespace vocroz::session
