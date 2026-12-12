// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッション管理の公開 API の実装。
// 状態と共通の副作用は HostContext、UI のコマンドは HostCommandHandler、子機からの通知は
// HostPeerHandler が持ち、ここでは起動、ランデブーサーバー、出力デバイスの抜去、時間経過の
// 処理と振り分けだけを行う。
// 状態の遷移は src/state/ の遷移表に従う。

#include "vocroz/session/host_session.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vocroz/control_protocol/constants.h"
#include "vocroz/session/invite_code.h"

#include "detail/text_utils.h"
#include "host_command_handler.h"
#include "host_context.h"
#include "host_peer_handler.h"
#include "session_constants.h"
#include "state/output_device_state_machine.h"
#include "state/session_state_machine.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ConnectionState;
using cp::ErrorCode;
using cp::SessionState;
using state::ConnectionEvent;
using state::SessionEvent;

}  // namespace

class HostSession::Impl {
public:
    Impl(Config config, Ports ports) : ctx(std::move(config), ports) {}

    void start() {
        auto loaded = ctx.ports.settings.load_host();
        if (loaded) {
            ctx.settings = std::move(loaded).value();
        } else {
            ctx.log(loaded.error() == SettingsError::kNotFound ? common::LogLevel::kInfo
                                                               : common::LogLevel::kWarning,
                    "親機の設定を読めなかったため、既定値で起動します");
        }
        if (!detail::is_displayable_text(ctx.settings.session_name, kMaxSessionNameBytes)) {
            ctx.settings.session_name.clear();
        }
        ctx.settings.master_gain_db = clamp_fader(ctx.settings.master_gain_db);
        ctx.master.gain_db = ctx.settings.master_gain_db;
        // 保存した値がどうであれ、Master はミュートで始める（設定の破損時も同じ）。
        ctx.ports.mixer.set_master_muted(true);
        ctx.ports.mixer.set_master_gain(ctx.master.gain_db);
        // 壊れた値や範囲外の値（制限を変えた古い設定など）は、既定の低遅延プロファイルに戻す。
        const double latency = ctx.settings.latency_target_ms;
        ctx.apply_latency_target(std::isfinite(latency) && latency >= cp::kMinLatencyTargetMs &&
                                         latency <= cp::kMaxLatencyTargetMs
                                     ? latency
                                     : kDefaultLatencyTargetMs);
        // 保存したルーティングの挿入を読み込むときに戻すので、ルーティングより先に読む。
        if (auto states = ctx.ports.settings.load_plugin_states()) {
            ctx.plugin_states = std::move(states).value();
        } else if (states.error() != SettingsError::kNotFound) {
            ctx.log(common::LogLevel::kWarning,
                    "プラグインの状態を読めなかったため、挿入は既定の状態で始めます");
        }
        ctx.restore_routing();
        // 保存した MIDI デバイスの経路のポートだけを開く。承認待ちで適用していない経路の
        // ポートは、適用したときに開く。
        ctx.sync_midi_devices();
        ctx.restore_external_output();
        ctx.restore_video_output();
        // 録る対象のバスを確かめるので、ルーティングを戻した後で戻す。録音も再生も止めたまま。
        ctx.media.restore(ctx.settings.recorder,
                          [this](const std::string& id) { return ctx.recording_label(id); });
        // 映像の番組を戻す。ソースは PENDING から始め、映像のプロセスが起動してから探す。
        // 静止画はメディアフォルダからの相対パスなので、フォルダを先に伝える。
        ctx.video.set_media_folder(ctx.media.recorder().config.folder);
        if (ctx.video.restore(ctx.settings.video)) {
            ctx.log(common::LogLevel::kWarning,
                    "保存した映像のソースかシーンの一部を戻せなかったため、除いて始めます");
        }
        ctx.refresh_output_devices();
        open_saved_output_device();
    }

    // 保存した ID のデバイスだけを開く。開けなければ未選択のままにし、ほかのデバイスへは
    // 切り替えない（出力デバイスを暗黙にフォールバックしない）。保存した ID は消さず、
    // 次の起動でまた試す。
    void open_saved_output_device() {
        if (!ctx.settings.output_device_id) {
            return;
        }
        const auto id = *ctx.settings.output_device_id;
        if (!ctx.open_output(id)) {
            ctx.log(common::LogLevel::kWarning, "保存した出力デバイスを開けませんでした");
        }
    }

    // --- ランデブーサーバー ---

    void on_invite_registered(const InviteToken& token,
                              const common::Result<RegisteredInvite, ErrorCode>& registered) {
        if (!ctx.invites.is_issuing(token)) {
            // 終了や発行し直しで不要になった要求の結果。登録できていたら、すぐに失効させる。
            if (registered) {
                ctx.ports.rendezvous.revoke_invite(registered.value().code,
                                                   registered.value().revoke_key);
            }
            return;
        }
        // 招待 URL には親機の鍵の指紋を入れる（docs/adr/0054-invite-host-key-fingerprint.md）。
        // 指紋を計算できなければ子機が親機を確かめられる URL を作れないので、登録の失敗として扱い、
        // 登録できた招待はすぐに失効させる。
        common::Result<RegisteredInvite, ErrorCode> result = registered;
        std::optional<HostKeyFingerprint> fingerprint;
        if (registered) {
            auto computed = HostKeyFingerprint::of(ctx.config.host_public_key);
            if (computed) {
                fingerprint = std::move(computed).value();
            } else {
                ctx.ports.rendezvous.revoke_invite(registered.value().code,
                                                   registered.value().revoke_key);
                result = common::make_unexpected(ErrorCode::kEngineError);
            }
        }
        if (!result) {
            ctx.invites.cancel_issue();
            if (ctx.session.state == SessionState::kCreating) {
                ctx.session.error_code = result.error();
                ctx.advance_session(SessionEvent::kFault);
                ctx.mute_master(cp::MasterMuteReason::kSafety);
            } else {
                // 発行し直しの失敗。参加済みの子機には影響しないので、間隔を置いて再試行する。
                ctx.next_issue_at = ctx.ports.clock.now() + kInviteRetryInterval;
                ctx.log(common::LogLevel::kWarning, "招待を発行し直せませんでした。再試行します");
            }
            ctx.publish_session();
            return;
        }
        ctx.invites.complete_issue(token, result.value(), ctx.ports.clock.now() + kInviteLifetime);
        ctx.session.invite_url =
            make_invite_url(ctx.config.invite_base_url, Invite{result.value().code, *fingerprint});
        if (ctx.session.state == SessionState::kCreating) {
            ctx.advance_session(SessionEvent::kCreated);
        }
        ctx.publish_session();
    }

    // --- 出力デバイス ---

    void on_output_device_lost() {
        // 抜けたデバイスの後始末。状態が OPEN でなくても閉じておく（閉じるのは冪等）。
        ctx.ports.outputs.close_output();
        if (!ctx.advance_output(state::OutputDeviceEvent::kLost)) {
            return;
        }
        // ID は残し、挿し直したデバイスを選び直しやすくする。
        ctx.session.output_device_name.reset();
        ctx.refresh_output_devices();
        // 別のデバイスへは流さず、Master を止めてオペレーターの選択を待つ（フェイルセーフ）。
        ctx.mute_master(cp::MasterMuteReason::kSafety);
        ctx.publish_session();
        ctx.notice(cp::NoticeSeverity::kWarning, "output_lost", {});
    }

    void on_engine_fault(ErrorCode code) {
        if (!state::next_state(ctx.session.state, SessionEvent::kFault)) {
            return;
        }
        ctx.session.error_code = code;
        ctx.advance_session(SessionEvent::kFault);
        ctx.mute_master(cp::MasterMuteReason::kSafety);
        ctx.publish_session();
    }

    void revoke_invite() {
        if (!ctx.accepting_joins()) {
            return;
        }
        ctx.replace_invite();
        ctx.publish_session();
    }

    void tick() {
        const auto now = ctx.ports.clock.now();
        if (ctx.accepting_joins()) {
            bool changed = false;
            if (ctx.invites.expire_if_due(now)) {
                // 期限切れの招待はサーバーでも解決できなくなるので、新しい招待に差し替える。
                ctx.session.invite_url.reset();
                ctx.issue_invite();
                changed = true;
            } else if (ctx.invites.current() == nullptr && !ctx.invites.issuing() &&
                       (!ctx.next_issue_at || now >= *ctx.next_issue_at)) {
                ctx.issue_invite();
            }
            if (changed) {
                ctx.publish_session();
            }
        }
        if (!ctx.inserts.collect_faults().empty()) {
            // ノードは失敗の印で既に無音にしている。経路は挿入を外して挿し直すまで戻さない。
            ctx.log(common::LogLevel::kWarning,
                    "挿入のプラグインが処理中に失敗したため、その経路を無音にしました");
            ctx.publish_plugins();
        }
        for (auto& p : ctx.registry.participants()) {
            if (p.strip.connection_state == ConnectionState::kReconnecting &&
                p.reconnecting_since && now - *p.reconnecting_since >= kReconnectGrace) {
                // 同じ子機のストリップはそろって LOST になるので、通知は 1 回だけになる。
                ctx.advance_participant(p, ConnectionEvent::kGraceExpired);
                ctx.release_peer(p);
                ctx.notice(cp::NoticeSeverity::kWarning, "participant_lost", label(p.strip));
            }
        }
        ctx.media.tick();
        peers.tick();
    }

    HostContext ctx;
    // ハンドラーは ctx を参照するので、ctx より後に宣言して先に破棄されるようにする。
    HostCommandHandler commands{ctx};
    HostPeerHandler peers{ctx};
};

HostSession::HostSession(Config config, Ports ports)
    : impl_(std::make_unique<Impl>(std::move(config), ports)) {}

HostSession::~HostSession() = default;

void HostSession::on_video_source_event(const std::string& source_id,
                                        video::SourceStatusEvent event) {
    impl_->ctx.video.on_source_event(source_id, event);
}

void HostSession::on_video_recording_report(const video::VideoRecordingReport& report) {
    impl_->ctx.video_recorder.on_report(report);
}

void HostSession::on_video_recovery_report(const video::VideoRecoveryReport& report) {
    impl_->ctx.video_recorder.on_recovery(report);
}

void HostSession::on_video_process_state(control_protocol::VideoProcessState state) {
    impl_->ctx.video_recorder.on_process_state(state);
    impl_->ctx.video_output.on_process_state(state);
}

void HostSession::on_video_stream_report(const video::VideoStreamReport& report) {
    impl_->ctx.video_output.on_report(report);
}

std::string HostSession::media_folder() const {
    return impl_->ctx.media.recorder().config.folder;
}

void HostSession::recover_video_recordings(const std::vector<std::string>& paths) {
    impl_->ctx.video_recorder.recover(paths);
}

void HostSession::on_video_process_restarted() {
    impl_->ctx.video.on_process_restarted();
}

void HostSession::start() {
    impl_->start();
}

void HostSession::handle_ui_message(const control_protocol::UiToEngineMessage& message) {
    impl_->commands.handle_ui_message(message);
}

void HostSession::on_invite_registered(
    const InviteToken& token,
    const common::Result<RegisteredInvite, control_protocol::ErrorCode>& result) {
    impl_->on_invite_registered(token, result);
}

void HostSession::on_peer_connected(PeerHandle peer) {
    impl_->peers.on_peer_connected(peer);
}

void HostSession::on_peer_message(PeerHandle peer, std::span<const std::uint8_t> message) {
    impl_->peers.on_peer_message(peer, message);
}

void HostSession::on_peer_established(PeerHandle peer) {
    impl_->peers.on_peer_established(peer);
}

void HostSession::on_peer_path_failed(PeerHandle peer) {
    impl_->peers.on_peer_path_failed(peer);
}

void HostSession::on_peer_timeout(PeerHandle peer) {
    impl_->peers.on_peer_timeout(peer);
}

void HostSession::on_peer_resumed(PeerHandle peer) {
    impl_->peers.on_peer_resumed(peer);
}

void HostSession::on_peer_closed(PeerHandle peer) {
    impl_->peers.on_peer_closed(peer);
}

void HostSession::on_signal_state(PeerHandle peer, control_protocol::SignalState state) {
    impl_->peers.on_signal_state(peer, state);
}

void HostSession::on_output_device_lost() {
    impl_->on_output_device_lost();
}

void HostSession::on_engine_fault(control_protocol::ErrorCode code) {
    impl_->on_engine_fault(code);
}

void HostSession::on_external_output_test_finished(control_protocol::ExternalOutputResult result) {
    auto& ctx = impl_->ctx;
    if (ctx.external_output.finish_test(result)) {
        ctx.publish_external_output();
    }
}

void HostSession::set_available_plugins(std::vector<PluginDescription> plugins,
                                        std::span<const PluginScanRecord> blocked) {
    auto& ctx = impl_->ctx;
    const auto dropped = ctx.plugin_status.set_catalog(plugins, blocked);
    if (dropped.plugins > 0) {
        ctx.log(common::LogLevel::kWarning,
                "識別子か名前が長すぎるプラグインを、プラグインの一覧に載せませんでした");
    }
    if (dropped.blocked > 0) {
        ctx.log(common::LogLevel::kInfo,
                "読み込み不可のファイルが多いか、パスが長すぎるため、一部を UI に載せませんでした");
    }
    const bool staged = ctx.routing.info().staged.has_value();
    ctx.routing.set_plugins(std::move(plugins), ctx.strip_ids());
    if (staged) {
        // 一覧が変わると、ステージング中の挿入の検証の結果が変わることがある。
        ctx.publish_routing();
    }
    ctx.publish_plugins();
    ctx.publish_plugin_catalog();
}

void HostSession::set_plugin_scanning(bool scanning) {
    auto& ctx = impl_->ctx;
    if (ctx.plugin_status.set_scanning(scanning)) {
        ctx.publish_plugins();
    }
}

void HostSession::on_plugin_editor_failed(const std::string& insert_id) {
    auto& ctx = impl_->ctx;
    const auto inserts = plugin_slots(ctx.routing.info().applied);
    const auto insert = std::find_if(
        inserts.begin(), inserts.end(),
        [&](const control_protocol::RoutingInsert& i) { return i.entity_id == insert_id; });
    if (insert == inserts.end()) {
        return;
    }
    ctx.log(common::LogLevel::kWarning, "プラグインのエディターを開けませんでした");
    // エディターを開けなくても処理は続けるので、状態ではなく一度だけの通知で知らせる。
    ctx.notice(control_protocol::NoticeSeverity::kWarning, "plugin_editor_failed",
               ctx.plugin_name(insert->plugin_id));
}

void HostSession::on_plugin_states_captured(std::vector<SavedPluginState> states) {
    impl_->ctx.store_plugin_states(std::move(states));
}

void HostSession::on_plugin_loaded(
    const std::string& insert_id, PluginLoadTicket ticket,
    common::Result<std::shared_ptr<audio_core::PluginProcessor>, PluginLoadError> result) {
    auto& ctx = impl_->ctx;
    const bool ok = result.has_value();
    if (!ctx.inserts.on_loaded(insert_id, ticket, std::move(result))) {
        return;
    }
    if (!ok) {
        // 経路は無音のまま（フェイルセーフ）。プラグインを通らない音は出さない。
        ctx.log(common::LogLevel::kWarning,
                "挿入のプラグインを読み込めなかったため、その経路を無音のままにします");
        ctx.publish_plugins();
        return;
    }
    // 構成は変えず、読み込みの済んだ挿入の経路をつないだグラフに差し替える。
    // 観測値の変化なので revision は進めない。
    ctx.reapply_routing("プラグインを読み込んだあとのルーティングをミキサーに適用できませんでした");
    ctx.publish_plugins();
}

void HostSession::on_midi_devices_listed(std::vector<cp::MidiDevice> devices) {
    auto& ctx = impl_->ctx;
    // UI のデコーダーが受け付けない長さのものを載せると、セッションの状態ごと捨てられるので除く。
    std::erase_if(devices, [](const cp::MidiDevice& device) {
        return device.id.empty() || device.id.size() > cp::kMaxMidiDeviceIdBytes ||
               device.name.size() > cp::kMaxTextBytes;
    });
    if (devices.size() > cp::kMaxMidiDevices) {
        devices.resize(cp::kMaxMidiDevices);
    }
    if (devices == ctx.session.midi_devices) {
        return;
    }
    ctx.session.midi_devices = std::move(devices);
    ctx.publish_session();
}

void HostSession::revoke_invite() {
    impl_->revoke_invite();
}

void HostSession::tick() {
    impl_->tick();
}

control_protocol::MixerSnapshot HostSession::snapshot() const {
    return impl_->ctx.snapshot();
}

}  // namespace vocroz::session
