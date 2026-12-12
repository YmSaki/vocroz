// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機の UI から届いたコマンドの適用の実装。
// 離散コマンドは「重複 → 対象の有無（NOT_FOUND）→ revision（REVISION_CONFLICT）→
// 種類と状態（INVALID_STATE）」の順に検査する。

#include "host_command_handler.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "vocroz/session/entity_ids.h"
#include "vocroz/session/ports/secret_store.h"
#include "vocroz/transport/srtp_master_key.h"

#include "detail/revision_utils.h"
#include "detail/token_utils.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ConnectionState;
using cp::ErrorCode;
using cp::SessionState;
using state::SessionEvent;

// 映像の番組のコマンド（docs/adr/0046-video-architecture.md）。
template <typename B>
constexpr bool kIsVideoCommand =
    std::is_same_v<B, cp::AddVideoSource> || std::is_same_v<B, cp::SetVideoSource> ||
    std::is_same_v<B, cp::RemoveVideoSource> || std::is_same_v<B, cp::AddVideoScene> ||
    std::is_same_v<B, cp::SetVideoScene> || std::is_same_v<B, cp::RemoveVideoScene> ||
    std::is_same_v<B, cp::SetProgramScene> || std::is_same_v<B, cp::SetVideoCanvas> ||
    std::is_same_v<B, cp::SetVideoPreview> || std::is_same_v<B, cp::RestartVideoProcess>;

}  // namespace

HostCommandHandler::HostCommandHandler(HostContext& context) : ctx_(context) {}

void HostCommandHandler::handle_ui_message(const cp::UiToEngineMessage& message) {
    std::visit(
        [this](const auto& m) {
            using M = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<M, cp::Hello>) {
                // 前の接続から抜き差しされたデバイスがあるかもしれないので、列挙し直してから送る。
                ctx_.refresh_output_devices();
                ctx_.ports.ui.publish(cp::MixerSnapshotEvent{ctx_.snapshot()});
                // プラグインの状態と一覧はスナップショットに入りきらないので、続けて送る。
                ctx_.publish_plugins();
                ctx_.publish_plugin_catalog();
                // 映像の録画と外部出力の状態は、映像の番組の前に送る（映像のプロセスの状態を最後に送る順を
                // 変えない）。
                ctx_.video_recorder.publish();
                ctx_.video_output.publish();
                // 映像のソースとシーンも 1 つずつのイベントにしないと入りきらないので、続けて送る。
                ctx_.video.publish_all();
            } else if constexpr (std::is_same_v<M, cp::DiscreteCommand>) {
                handle_discrete(m);
            } else if constexpr (std::is_same_v<M, cp::SetVideoLayerGeometry>) {
                ctx_.video.set_layer_geometry(m);
            } else {
                static_assert(std::is_same_v<M, cp::SetGain>);
                handle_gain(m);
            }
        },
        message);
}

// --- 離散コマンド ---

void HostCommandHandler::handle_discrete(const cp::DiscreteCommand& command) {
    if (!requests_.remember(command.request_id)) {
        return;
    }
    const auto result = apply(command);
    if (result) {
        ctx_.ports.ui.publish(cp::Ack{command.request_id, result.value()});
    } else {
        ctx_.ports.ui.publish(cp::Reject{command.request_id, result.error()});
    }
}

// entity の今の revision を返す。entity がなければ std::nullopt。
std::optional<cp::Revision> HostCommandHandler::revision_of(const std::string& entity_id) {
    if (entity_id == kSessionEntityId) {
        return ctx_.session.revision;
    }
    if (entity_id == kMasterEntityId) {
        return ctx_.master.revision;
    }
    if (const auto* p = ctx_.registry.find(entity_id)) {
        return p->strip.revision;
    }
    if (const auto* pending = ctx_.registry.find_pending(entity_id)) {
        return pending->entry.revision;
    }
    if (entity_id == kRoutingEntityId) {
        return ctx_.routing.info().revision;
    }
    if (entity_id == kExternalOutputEntityId) {
        return ctx_.external_output.info().revision;
    }
    if (entity_id == kPluginsEntityId) {
        return kPluginsRevision;
    }
    if (entity_id == kRecorderEntityId) {
        return ctx_.media.recorder().revision;
    }
    if (entity_id == kMediaPlayerEntityId) {
        return ctx_.media.player().revision;
    }
    if (const auto* level = ctx_.routing.find_level(entity_id)) {
        return level->revision;
    }
    if (entity_id == kVideoRecorderEntityId) {
        return ctx_.video_recorder.info().revision;
    }
    if (entity_id == kVideoOutputEntityId) {
        return ctx_.video_output.info().revision;
    }
    return ctx_.video.revision_of(entity_id);
}

HostCommandHandler::CommandResult HostCommandHandler::apply(const cp::DiscreteCommand& command) {
    const auto revision = revision_of(command.entity_id);
    if (!revision) {
        return common::make_unexpected(ErrorCode::kNotFound);
    }
    if (*revision != command.expected_revision) {
        return common::make_unexpected(ErrorCode::kRevisionConflict);
    }
    const auto& id = command.entity_id;
    // 認可: コマンドごとに対象にできる entity の種類を決め、それ以外は INVALID_STATE で拒む。
    // 子機のコマンド（Join など）は親機では受け付けない。
    return std::visit(
        [&](const auto& body) -> CommandResult {
            using B = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<B, cp::CreateSession>) {
                return id == kSessionEntityId ? create_session() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::EndSession>) {
                return id == kSessionEntityId ? end_session() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::RevokeInvite>) {
                return id == kSessionEntityId ? revoke_invite() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetChannelMute>) {
                return set_channel_mute(id, body.muted);
            } else if constexpr (std::is_same_v<B, cp::SetMasterMute>) {
                return id == kMasterEntityId ? set_master_mute(body.muted) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::ApproveParticipant>) {
                return approve(id);
            } else if constexpr (std::is_same_v<B, cp::RejectParticipant>) {
                return reject(id);
            } else if constexpr (std::is_same_v<B, cp::RemoveStrip>) {
                return remove_strip(id);
            } else if constexpr (std::is_same_v<B, cp::StageRouting>) {
                return id == kRoutingEntityId ? stage_routing(body.config) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::CommitRouting>) {
                return id == kRoutingEntityId ? commit_routing(body.approve_feedback)
                                              : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::DiscardRouting>) {
                return id == kRoutingEntityId ? discard_routing() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetRouteMute>) {
                return set_route_mute(id, body.muted);
            } else if constexpr (std::is_same_v<B, cp::SelectOutput>) {
                return id == kSessionEntityId ? select_output(body.device_id) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetReturnMute>) {
                return set_return_mute(id, body.muted);
            } else if constexpr (std::is_same_v<B, cp::SetLatencyTarget>) {
                return id == kSessionEntityId ? set_latency_target(body.target_ms)
                                              : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetExternalOutputConfig>) {
                return id == kExternalOutputEntityId ? set_external_output_config(body.config)
                                                     : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetExternalOutputKey>) {
                return id == kExternalOutputEntityId ? set_external_output_key(body.key)
                                                     : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetExternalOutputRunning>) {
                return id == kExternalOutputEntityId ? set_external_output_running(body.running)
                                                     : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::TestExternalOutput>) {
                return id == kExternalOutputEntityId ? test_external_output() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::RescanPlugins>) {
                return id == kPluginsEntityId ? rescan_plugins() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::MidiPanic>) {
                return id == kPluginsEntityId ? midi_panic() : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::OpenPluginEditor>) {
                return id == kPluginsEntityId ? open_plugin_editor(body.insert_id)
                                              : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::ReloadPlugin>) {
                return id == kPluginsEntityId ? reload_plugin(body.insert_id) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetPluginTrusted>) {
                return id == kPluginsEntityId ? set_plugin_trusted(body.plugin_id, body.trusted)
                                              : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetRecorderConfig>) {
                return id == kRecorderEntityId ? set_recorder_config(body.config) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetRecording>) {
                return id == kRecorderEntityId
                           ? ctx_.media.set_recording(body.recording, recording_label())
                           : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::LoadMedia>) {
                return id == kMediaPlayerEntityId ? ctx_.media.load(body.path) : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetMediaTransport>) {
                return id == kMediaPlayerEntityId
                           ? ctx_.media.set_transport(body.transport, media_target())
                           : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SeekMedia>) {
                return id == kMediaPlayerEntityId ? ctx_.media.seek(body.position_ms)
                                                  : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetMediaTarget>) {
                return id == kMediaPlayerEntityId
                           ? ctx_.media.set_target(body.target, media_target())
                           : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::RefreshMediaLibrary>) {
                return id == kMediaPlayerEntityId ? ctx_.media.refresh_library() : invalid_state();
            } else if constexpr (kIsVideoCommand<B>) {
                return apply_video(id, body);
            } else if constexpr (std::is_same_v<B, cp::SetVideoRecording>) {
                // 録画は保存する状態ではないので、saved() を通さない。
                return id == kVideoRecorderEntityId
                           ? ctx_.video_recorder.set_recording(body.recording,
                                                               ctx_.media.recorder().config.folder)
                           : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetVideoOutputConfig>) {
                return id == kVideoOutputEntityId ? set_video_output_config(body.config)
                                                  : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetVideoOutputPassphrase>) {
                return id == kVideoOutputEntityId ? set_video_output_passphrase(body.passphrase)
                                                  : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::SetVideoOutputRunning>) {
                // 送信中かどうかは保存する状態ではないので、saved() を通さない。
                return id == kVideoOutputEntityId ? ctx_.video_output.set_running(body.running)
                                                  : invalid_state();
            } else if constexpr (std::is_same_v<B, cp::TestVideoOutput>) {
                return id == kVideoOutputEntityId ? ctx_.video_output.test() : invalid_state();
            } else {
                static_assert(
                    std::is_same_v<B, cp::Join> || std::is_same_v<B, cp::Leave> ||
                    std::is_same_v<B, cp::SelectInput> || std::is_same_v<B, cp::SetSendMute> ||
                    std::is_same_v<B, cp::SetInputChannels> || std::is_same_v<B, cp::SetAppAudio> ||
                    std::is_same_v<B, cp::SelectMidiInput> ||
                    // 更新の確認と適用は remote-pa が受け持ち、エンジンには届かない
                    // （docs/adr/0013-installer-and-updater.md）。
                    std::is_same_v<B, cp::CheckUpdate> || std::is_same_v<B, cp::ApplyUpdate> ||
                    // 診断レポートも remote-pa が受け持つ
                    // （docs/adr/0061-diagnostic-report-from-ui.md）。
                    std::is_same_v<B, cp::CreateDiagnosticReport>);
                return invalid_state();
            }
        },
        command.body);
}

HostCommandHandler::CommandResult HostCommandHandler::invalid_state() {
    return common::make_unexpected(ErrorCode::kInvalidState);
}

HostCommandHandler::CommandResult HostCommandHandler::create_session() {
    if (!ctx_.advance_session(SessionEvent::kCreate)) {
        return invalid_state();
    }
    ctx_.session.name = ctx_.settings.session_name;
    ctx_.session.error_code.reset();
    ctx_.session.invite_url.reset();
    ctx_.rendezvous_id = detail::random_bytes<std::tuple_size_v<RendezvousId>>(ctx_.ports.random);
    ctx_.next_issue_at.reset();
    detail::bump_revision(ctx_.session.revision);
    ctx_.publish_session();
    ctx_.issue_invite();
    return ctx_.session.revision;
}

HostCommandHandler::CommandResult HostCommandHandler::end_session() {
    if (ctx_.session.state == SessionState::kError) {
        // エラーの確認。残っている接続とストリップを片付けて IDLE へ戻る。
        ctx_.teardown();
        ctx_.advance_session(SessionEvent::kRecover);
    } else {
        if (!ctx_.advance_session(SessionEvent::kEnd)) {
            return invalid_state();
        }
        detail::bump_revision(ctx_.session.revision);
        ctx_.publish_session();
        ctx_.teardown();
        ctx_.advance_session(SessionEvent::kEnded);
    }
    ctx_.session.name.clear();
    ctx_.session.error_code.reset();
    ctx_.session.invite_url.reset();
    detail::bump_revision(ctx_.session.revision);
    ctx_.publish_session();
    return ctx_.session.revision;
}

HostCommandHandler::CommandResult HostCommandHandler::revoke_invite() {
    // 招待はセッションがあって参加を受け付けている間だけある。作成中や終了後に失効させる招待はない。
    if (!ctx_.accepting_joins()) {
        return invalid_state();
    }
    ctx_.replace_invite();
    // 招待 URL が変わったので revision を進め、古い URL を表示した UI
    // からの操作を競合として拒否する。
    detail::bump_revision(ctx_.session.revision);
    ctx_.publish_session();
    return ctx_.session.revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_channel_mute(const std::string& entity_id,
                                                                       bool muted) {
    auto* p = ctx_.registry.find(entity_id);
    if (p == nullptr) {
        return invalid_state();
    }
    if (p->strip.channel_muted != muted) {
        p->strip.channel_muted = muted;
        ctx_.ports.mixer.set_channel_muted(p->strip.entity_id, muted);
        detail::bump_revision(p->strip.revision);
        ctx_.publish_channel(*p);
    }
    return p->strip.revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_master_mute(bool muted) {
    if (muted) {
        if (!ctx_.master.master_muted) {
            ctx_.mute_master(cp::MasterMuteReason::kOperator);
        }
    } else if (ctx_.master.master_muted) {
        // SAFETY のミュートも、解除できるのはオペレーターの明示的な操作だけ。
        ctx_.master.master_muted = false;
        ctx_.master.master_mute_reason.reset();
        ctx_.ports.mixer.set_master_muted(false);
        detail::bump_revision(ctx_.master.revision);
        ctx_.publish_master();
    }
    return ctx_.master.revision;
}

HostCommandHandler::CommandResult HostCommandHandler::approve(const std::string& entity_id) {
    const auto* pending = ctx_.registry.find_pending(entity_id);
    if (pending == nullptr) {
        return invalid_state();
    }
    // 子機の入力ごとにストリップを作るので、すべての入力のぶんの空きが要る。
    if (ctx_.registry.participants().size() + pending->streams.size() > kMaxChannelStrips) {
        return invalid_state();
    }
    const auto revision = pending->entry.revision;
    const auto peer = pending->peer;
    const auto token = detail::random_bytes<std::tuple_size_v<ReconnectToken>>(ctx_.ports.random);
    const std::string participant_id =
        ctx_.registry.add_participant(*pending, token).strip.participant_id;
    ctx_.registry.remove_pending(entity_id);
    const auto strips = ctx_.registry.strips_of(participant_id);
    for (const Participant* strip : strips) {
        ctx_.ports.mixer.add_channel(strip->strip.entity_id);
    }
    ctx_.admit_streams(peer, participant_id);
    ctx_.sync_return(*strips.front());
    ctx_.send(peer, wire::JoinApproved{token});
    ctx_.publish_pending();
    for (const Participant* strip : strips) {
        ctx_.publish_channel(*strip);
    }
    return revision;
}

HostCommandHandler::CommandResult HostCommandHandler::reject(const std::string& entity_id) {
    const auto* pending = ctx_.registry.find_pending(entity_id);
    if (pending == nullptr) {
        return invalid_state();
    }
    const auto revision = pending->entry.revision;
    const auto peer = pending->peer;
    ctx_.registry.remove_pending(entity_id);
    // 拒否された参加者にはストリップも接続状態も割り当てない。
    ctx_.deny(peer, ErrorCode::kRejected);
    ctx_.publish_pending();
    return revision;
}

HostCommandHandler::CommandResult HostCommandHandler::remove_strip(const std::string& entity_id) {
    auto* p = ctx_.registry.find(entity_id);
    if (p == nullptr) {
        return invalid_state();
    }
    // 音を出しうるストリップを消さないよう、削除できるのは接続が終わったものだけにする。
    if (p->strip.connection_state != ConnectionState::kLost &&
        p->strip.connection_state != ConnectionState::kFailed) {
        return invalid_state();
    }
    // 同じ子機の入力のストリップは接続状態と再接続トークンを共有するので、まとめて削除する。
    // どれも接続が終わっているので、音を出しうるストリップは消さない。
    const auto revision = p->strip.revision;
    const std::string participant_id = p->strip.participant_id;
    ctx_.remove_participant_strips(participant_id);
    return revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_return_mute(const std::string& entity_id,
                                                                      bool muted) {
    auto* p = ctx_.registry.find(entity_id);
    if (p == nullptr) {
        return invalid_state();
    }
    if (p->strip.return_muted != muted) {
        // 返送は子機 1 台に 1 本なので、同じ子機のストリップはすべて同じ返送の状態を持つ。
        // どのストリップから操作しても、その子機のすべてのストリップに反映する。
        // 解除のたびに世代番号を進め、ミュート前に送ったフレームと解除後のフレームを子機が
        // 区別できるようにする（制御メッセージとメディアの到着順は逆転しうる）。
        const std::uint32_t epoch = muted ? p->return_epoch : p->return_epoch + 1;
        const auto strips = ctx_.registry.strips_of(p->strip.participant_id);
        for (Participant* strip : strips) {
            strip->return_epoch = epoch;
            strip->strip.return_muted = muted;
            detail::bump_revision(strip->strip.revision);
        }
        ctx_.sync_return(*p);
        for (const Participant* strip : strips) {
            ctx_.publish_channel(*strip);
        }
    }
    return p->strip.revision;
}

// --- ルーティング ---

HostCommandHandler::CommandResult HostCommandHandler::stage_routing(
    const cp::RoutingConfig& config) {
    // ステージングは検証の結果を示すための段階なので、問題のある構成も受け付けて理由を返す。
    ctx_.routing.stage(config, ctx_.strip_ids());
    ctx_.publish_routing();
    return ctx_.routing.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::commit_routing(bool approve_feedback) {
    if (auto committed = ctx_.commit_staged_routing(approve_feedback); !committed) {
        // 検証し直した結果が変わっていることがあるので、拒否の理由を UI が示せるよう知らせる。
        ctx_.publish_routing();
        return common::make_unexpected(committed.error());
    }
    // 消えたバスとセンドの seq は、同じ entity_id が作り直されたときに古い値と比べないよう忘れる。
    std::erase_if(route_gain_order_, [this](const auto& entry) {
        return ctx_.routing.find_level(entry.first) == nullptr;
    });
    ctx_.publish_routing();
    // 本番中に落ちても、次の起動で同じバスと出力の構成に戻れるよう、適用のたびに保存する。
    // プラグインの状態も同じ時機に取る（docs/adr/0042-plugin-insert.md）。
    ctx_.save_settings();
    ctx_.capture_plugin_states();
    return ctx_.routing.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::discard_routing() {
    if (auto discarded = ctx_.routing.discard(); !discarded) {
        return common::make_unexpected(discarded.error());
    }
    ctx_.publish_routing();
    return ctx_.routing.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_route_mute(const std::string& entity_id,
                                                                     bool muted) {
    auto* level = ctx_.routing.find_level(entity_id);
    if (level == nullptr) {
        return invalid_state();
    }
    if (level->muted != muted) {
        level->muted = muted;
        ctx_.ports.mixer.set_route_muted(entity_id, muted);
        detail::bump_revision(level->revision);
        ctx_.publish_route_level(*level);
    }
    return level->revision;
}

// --- 目標レイテンシー ---

HostCommandHandler::CommandResult HostCommandHandler::set_latency_target(double target_ms) {
    // 範囲は control-protocol の信頼境界で検証済み。同じ値なら何も変えない。
    if (target_ms != ctx_.session.latency_target_ms) {
        ctx_.apply_latency_target(target_ms);
        detail::bump_revision(ctx_.session.revision);
        ctx_.publish_session();
        ctx_.save_settings();
    }
    return ctx_.session.revision;
}

// --- 出力デバイス ---

HostCommandHandler::CommandResult HostCommandHandler::select_output(
    const std::optional<std::string>& device_id) {
    ctx_.refresh_output_devices();
    const bool already_open = ctx_.session.output_device_state == cp::OutputDeviceState::kOpen &&
                              ctx_.session.output_device_id == device_id;
    const bool already_none =
        !device_id && ctx_.session.output_device_state == cp::OutputDeviceState::kNone;
    if (already_open || already_none) {
        // 開き直すと音が途切れるので何もしない。一覧だけは新しくなっているので知らせる。
        ctx_.publish_session();
        return ctx_.session.revision;
    }
    bool opened = true;
    if (device_id) {
        opened = ctx_.open_output(*device_id);
    } else {
        ctx_.close_output();
        ctx_.settings.output_device_id.reset();
        ctx_.save_settings();
    }
    // 開けなかったときも、前のデバイスは閉じて状態が変わっているので revision を進めて知らせる。
    // Master のミュートは変えない（音を出すかはオペレーターが Master で決める）。
    detail::bump_revision(ctx_.session.revision);
    ctx_.publish_session();
    if (!opened) {
        ctx_.log(common::LogLevel::kWarning, "選択した出力デバイスを開けませんでした");
        return common::make_unexpected(ErrorCode::kDeviceUnavailable);
    }
    return ctx_.session.revision;
}

// --- SRTP 外部出力 ---

HostCommandHandler::CommandResult HostCommandHandler::set_external_output_config(
    const cp::ExternalOutputConfig& config) {
    if (!ctx_.is_external_output_source(config.source_id)) {
        return common::make_unexpected(ErrorCode::kNotFound);
    }
    const auto before = ctx_.external_output.info().revision;
    if (auto set = ctx_.external_output.set_config(config); !set) {
        return common::make_unexpected(set.error());
    }
    if (ctx_.external_output.info().revision != before) {
        ctx_.settings.external_output = config;
        ctx_.save_settings();
        ctx_.publish_external_output();
    }
    return ctx_.external_output.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_external_output_key(
    const std::string& text) {
    // 鍵の形式の検証は transport の信頼境界（parse_srtp_master_key()）に任せる。
    auto key = transport::parse_srtp_master_key(text);
    if (!key) {
        return invalid_state();
    }
    if (auto set = ctx_.external_output.set_key(key.value()); !set) {
        return common::make_unexpected(set.error());
    }
    // 保存するのは受信機に貼り付けるのと同じ形式の文字列。読み込みでも同じパーサーで検証する。
    const std::string formatted = transport::format_srtp_master_key(key.value());
    const std::vector<std::uint8_t> bytes(formatted.begin(), formatted.end());
    if (!ctx_.ports.secrets.save(SecretSlot::kExternalOutputKey, bytes)) {
        // 保存できなくても今回の起動では使える。次の起動では未設定に戻るので記録だけ残す。
        ctx_.log(common::LogLevel::kWarning, "外部出力の鍵を保存できませんでした");
    }
    ctx_.publish_external_output();
    return ctx_.external_output.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_external_output_running(bool running) {
    auto& book = ctx_.external_output;
    const auto state = book.info().state;
    if (!running) {
        if (state != cp::ExternalOutputState::kStopped) {
            ctx_.ports.external_output.stop();
            book.record_stop();
            ctx_.publish_external_output();
        }
        return book.info().revision;
    }
    if (state == cp::ExternalOutputState::kRunning) {
        return book.info().revision;
    }
    if (state == cp::ExternalOutputState::kTesting ||
        !ctx_.is_external_output_source(book.info().config.source_id)) {
        return invalid_state();
    }
    // 宛先か鍵がなければ始めない（平文では送らない）。
    const auto plan = book.plan();
    if (!plan) {
        return common::make_unexpected(plan.error());
    }
    const auto started = ctx_.ports.external_output.start(plan.value(), *book.key());
    book.record_start(started);
    ctx_.publish_external_output();
    if (!started) {
        ctx_.notice(cp::NoticeSeverity::kWarning, "external_output_failed", {});
    }
    return book.info().revision;
}

HostCommandHandler::CommandResult HostCommandHandler::test_external_output() {
    auto& book = ctx_.external_output;
    // 接続テストは止めている間だけ行う。送信中に試験音を混ぜない。
    if (book.info().state != cp::ExternalOutputState::kStopped) {
        return invalid_state();
    }
    const auto plan = book.plan();
    if (!plan) {
        return common::make_unexpected(plan.error());
    }
    book.record_test_start(ctx_.ports.external_output.start_test(plan.value(), *book.key()));
    ctx_.publish_external_output();
    return book.info().revision;
}

// --- 映像の外部出力 ---

HostCommandHandler::CommandResult HostCommandHandler::set_video_output_config(
    const cp::VideoOutputConfig& config) {
    const auto before = ctx_.video_output.info().revision;
    auto result = ctx_.video_output.set_config(config);
    if (result && result.value() != before) {
        ctx_.settings.video_output = config;
        ctx_.save_settings();
    }
    return result;
}

HostCommandHandler::CommandResult HostCommandHandler::set_video_output_passphrase(
    const std::string& passphrase) {
    auto result = ctx_.video_output.set_passphrase(passphrase);
    if (!result) {
        return result;
    }
    std::vector<std::uint8_t> bytes(passphrase.begin(), passphrase.end());
    if (!ctx_.ports.secrets.save(SecretSlot::kVideoOutputPassphrase, bytes)) {
        // 保存できなくても今回の起動では使える。次の起動では未設定に戻るので記録だけ残す
        // （passphrase そのものは記録しない）。
        ctx_.log(common::LogLevel::kWarning, "映像の外部出力の passphrase を保存できませんでした");
    }
    std::fill(bytes.begin(), bytes.end(), std::uint8_t{0});
    return result;
}

HostCommandHandler::CommandResult HostCommandHandler::rescan_plugins() {
    ctx_.ports.plugin_scan.request_rescan();
    // スキャンのスレッドが始めたと知らせる前に、すぐ「スキャン中」を見せる。
    if (ctx_.plugin_status.set_scanning(true)) {
        ctx_.publish_plugins();
    }
    return kPluginsRevision;
}

HostCommandHandler::CommandResult HostCommandHandler::midi_panic() {
    // 何度送っても同じ結果になる操作なので、状態を確かめずにすべての入力へ伝える。
    ctx_.ports.midi_inputs.panic_all();
    ctx_.log(common::LogLevel::kInfo, "オペレーターの操作で MIDI の Panic を送りました");
    return kPluginsRevision;
}

HostCommandHandler::CommandResult HostCommandHandler::open_plugin_editor(
    const std::string& insert_id) {
    // 音源の VSTi も挿入と同じ枠で読み込むので、同じコマンドでエディターを開ける。
    const auto inserts = plugin_slots(ctx_.routing.info().applied);
    const auto insert =
        std::find_if(inserts.begin(), inserts.end(),
                     [&](const cp::RoutingInsert& i) { return i.entity_id == insert_id; });
    if (insert == inserts.end()) {
        return common::make_unexpected(ErrorCode::kNotFound);
    }
    // エディターはインスタンスがあるときだけ開ける。読み込み中と失敗した挿入は開かない。
    const InsertSlot* slot = ctx_.inserts.find(insert_id);
    if (slot == nullptr || slot->state != InsertLoadState::kReady) {
        return invalid_state();
    }
    ctx_.ports.plugins.open_editor(insert_id, ctx_.plugin_name(insert->plugin_id));
    return kPluginsRevision;
}

HostCommandHandler::CommandResult HostCommandHandler::reload_plugin(const std::string& insert_id) {
    const auto inserts = plugin_slots(ctx_.routing.info().applied);
    if (std::none_of(inserts.begin(), inserts.end(),
                     [&](const cp::RoutingInsert& i) { return i.entity_id == insert_id; })) {
        return common::make_unexpected(ErrorCode::kNotFound);
    }
    // 読み込み直すのは失敗した挿入だけ。使用中の挿入を読み込み直すと、意図せず音が途切れるため。
    const InsertSlot* slot = ctx_.inserts.find(insert_id);
    if (slot == nullptr || slot->state != InsertLoadState::kFailed) {
        return invalid_state();
    }
    ctx_.inserts.reload(insert_id, ctx_.routing.plugins(), ctx_.plugin_states,
                        ctx_.settings.trusted_plugins);
    // 失敗したインスタンスの処理をグラフから外す。読み込みが済むまで、その経路は無音のまま。
    ctx_.reapply_routing(
        "プラグインを読み込み直す前のルーティングをミキサーに適用できませんでした");
    ctx_.log(common::LogLevel::kInfo, "オペレーターの操作で、失敗したプラグインを読み込み直します");
    ctx_.publish_plugins();
    return kPluginsRevision;
}

HostCommandHandler::CommandResult HostCommandHandler::set_plugin_trusted(
    const std::string& plugin_id, bool trusted) {
    auto& list = ctx_.settings.trusted_plugins;
    const auto it = std::find(list.begin(), list.end(), plugin_id);
    if ((it != list.end()) == trusted) {
        // 値を指定する操作なので、すでにその値なら何もしない。
        return kPluginsRevision;
    }
    if (trusted) {
        // 一覧にないプラグインは信頼済みにしない。使えない識別子で上限を埋めないため。
        const auto& plugins = ctx_.routing.plugins();
        if (std::none_of(plugins.begin(), plugins.end(),
                         [&](const PluginDescription& d) { return d.identifier == plugin_id; })) {
            return common::make_unexpected(ErrorCode::kNotFound);
        }
        if (list.size() >= kMaxTrustedPlugins) {
            return invalid_state();
        }
        list.push_back(plugin_id);
    } else {
        // 信頼をやめるのは、一覧にないプラグインでも受け付ける（使わなくなった信頼を消せるように）。
        list.erase(it);
    }
    // そのプラグインの挿入と音源を、状態を取ってから新しい実行の場所で読み込み直す。読み込みが
    // 済むまで、その経路は無音になる（docs/adr/0063-plugin-out-of-process.md）。
    if (!ctx_.inserts.reload_plugin(plugin_id, ctx_.routing.plugins(), ctx_.plugin_states, list)
             .empty()) {
        ctx_.reapply_routing(
            "実行の場所を変えたプラグインを外したルーティングをミキサーに適用できませんでした");
    }
    ctx_.log(common::LogLevel::kInfo,
             trusted ? "オペレーターの操作で、プラグインを信頼済み（インプロセス）にしました"
                     : "オペレーターの操作で、プラグインをアウトオブプロセスに戻しました");
    ctx_.save_settings();
    ctx_.publish_plugins();
    return kPluginsRevision;
}

// --- 連続値のコマンド ---

void HostCommandHandler::handle_gain(const cp::SetGain& command) {
    const auto gain = clamp_fader(command.gain_db);
    if (command.entity_id == kMasterEntityId) {
        if (!master_gain_order_.admit(command.origin, command.seq)) {
            return;
        }
        ctx_.master.gain_db = gain;
        ctx_.settings.master_gain_db = gain;
        ctx_.ports.mixer.set_master_gain(gain);
        ctx_.publish_master();
        ctx_.ports.ui.publish(
            cp::GainAck{command.entity_id, command.seq, ctx_.master.revision, command.origin});
        return;
    }
    if (auto* level = ctx_.routing.find_level(command.entity_id)) {
        handle_route_gain(*level, command);
        return;
    }
    auto* p = ctx_.registry.find(command.entity_id);
    if (p == nullptr) {
        // セッションや承認待ちにはフェーダーがない。SetGain には拒否の応答がないので捨てる。
        ctx_.log(common::LogLevel::kDebug, "フェーダーのない entity への SetGain を捨てました");
        return;
    }
    if (!p->gain_order.admit(command.origin, command.seq)) {
        return;
    }
    p->strip.gain_db = gain;
    ctx_.ports.mixer.set_channel_gain(p->strip.entity_id, gain);
    ctx_.publish_channel(*p);
    ctx_.ports.ui.publish(
        cp::GainAck{command.entity_id, command.seq, p->strip.revision, command.origin});
}

void HostCommandHandler::handle_route_gain(cp::RouteLevel& level, const cp::SetGain& command) {
    if (!route_gain_order_[level.entity_id].admit(command.origin, command.seq)) {
        return;
    }
    // バスとセンドのフェーダーも、チャンネルと同じ範囲（-∞〜+10 dB）にする。
    level.gain_db = clamp_fader(command.gain_db);
    ctx_.ports.mixer.set_route_gain(level.entity_id, level.gain_db);
    ctx_.publish_route_level(level);
    ctx_.ports.ui.publish(
        cp::GainAck{command.entity_id, command.seq, level.revision, command.origin});
}

// --- 録音とメディアプレイヤー ---

HostCommandHandler::CommandResult HostCommandHandler::set_recorder_config(
    const cp::RecorderConfig& config) {
    const auto before = ctx_.media.recorder().revision;
    auto result = ctx_.media.set_recorder_config(config, recording_label());
    if (result && result.value() != before) {
        // 静止画のソースはメディアフォルダから読むので、映像のプロセスにも伝える。
        ctx_.video.set_media_folder(ctx_.media.recorder().config.folder);
        ctx_.save_settings();
    }
    return result;
}

MediaDesk::SourceLabel HostCommandHandler::recording_label() const {
    return [this](const std::string& id) { return ctx_.recording_label(id); };
}

MediaDesk::TargetCheck HostCommandHandler::media_target() const {
    return [this](const std::string& id) { return ctx_.is_master_or_bus(id); };
}

}  // namespace vocroz::session

// --- 映像の番組（docs/adr/0046-video-architecture.md） ---
// 番組全体への操作は "video" だけを、ソースとシーンへの操作はその種類の entity だけを対象にでき、
// ほかの entity を指したら INVALID_STATE で拒む。

namespace vocroz::session {

bool HostCommandHandler::is_video_source(const std::string& id) const {
    return ctx_.video.production().find_source(id) != nullptr;
}

bool HostCommandHandler::is_video_scene(const std::string& id) const {
    return ctx_.video.production().find_scene(id) != nullptr;
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::AddVideoSource& body) {
    return id == kVideoEntityId ? saved(ctx_.video.add_source(body.source_id, body.config))
                                : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::SetVideoSource& body) {
    return is_video_source(id) ? saved(ctx_.video.set_source(id, body.config)) : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(
    const std::string& id, const cp::RemoveVideoSource& /*body*/) {
    return is_video_source(id) ? saved(ctx_.video.remove_source(id)) : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::AddVideoScene& body) {
    return id == kVideoEntityId ? saved(ctx_.video.add_scene(body.scene_id, body.config))
                                : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::SetVideoScene& body) {
    return is_video_scene(id) ? saved(ctx_.video.set_scene(id, body.config)) : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(
    const std::string& id, const cp::RemoveVideoScene& /*body*/) {
    return is_video_scene(id) ? saved(ctx_.video.remove_scene(id)) : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::SetProgramScene& body) {
    return id == kVideoEntityId ? saved(ctx_.video.set_program_scene(body.scene_id))
                                : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::SetVideoCanvas& body) {
    // 録画中と外部出力の接続中、送信中はキャンバスを変えない。エンコーダーは始めたときの大きさで
    // しかエンコードできない（録画と外部出力はエンコーダーを共有する）。
    if (id != kVideoEntityId || ctx_.video_recorder.recording() || ctx_.video_output.active()) {
        return invalid_state();
    }
    return saved(ctx_.video.set_canvas(body.canvas));
}

// プレビューの購読は保存する状態ではないので、saved() を通さない。
HostCommandHandler::CommandResult HostCommandHandler::apply_video(const std::string& id,
                                                                  const cp::SetVideoPreview& body) {
    return id == kVideoEntityId ? ctx_.video.set_preview(body.enabled) : invalid_state();
}

// 映像のプロセスの起動し直しも保存する状態ではないので、saved() を通さない。
HostCommandHandler::CommandResult HostCommandHandler::apply_video(
    const std::string& id, const cp::RestartVideoProcess& /*body*/) {
    return id == kVideoEntityId ? ctx_.video.restart_process() : invalid_state();
}

HostCommandHandler::CommandResult HostCommandHandler::saved(CommandResult result) {
    if (result) {
        ctx_.save_settings();
    }
    return result;
}

}  // namespace vocroz::session
