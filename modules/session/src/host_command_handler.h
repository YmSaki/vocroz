// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機の UI から届いたコマンドの適用。
// 重複した request_id の無視、revision の競合による拒否、コマンドごとの対象の検証（認可）を
// ここ 1 か所で行い、状態の変更と副作用は HostContext に任せる。
#pragma once

#include <map>
#include <optional>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/commands.h"

#include "gain_sequence_gate.h"
#include "host_context.h"
#include "request_deduplicator.h"
#include "session_constants.h"

namespace vocroz::session {

/// 親機の UI からのメッセージ（Hello、離散コマンド、SetGain）を処理する。
/// スレッド安全性: コントロールスレッドからだけ使う。
class HostCommandHandler {
public:
    /// @param context 親機のセッションの状態。このオブジェクトより長く生存すること。
    explicit HostCommandHandler(HostContext& context);

    /// UI からのメッセージを適用し、Ack、Reject、GainAck、スナップショットで応答する。
    void handle_ui_message(const control_protocol::UiToEngineMessage& message);

private:
    using CommandResult = common::Result<control_protocol::Revision, control_protocol::ErrorCode>;

    void handle_discrete(const control_protocol::DiscreteCommand& command);
    std::optional<control_protocol::Revision> revision_of(const std::string& entity_id);
    CommandResult apply(const control_protocol::DiscreteCommand& command);
    static CommandResult invalid_state();
    CommandResult create_session();
    CommandResult end_session();
    /// 招待を手動で失効させ、新しい招待に差し替える。
    CommandResult revoke_invite();
    CommandResult set_channel_mute(const std::string& entity_id, bool muted);
    CommandResult set_master_mute(bool muted);
    CommandResult approve(const std::string& entity_id);
    CommandResult reject(const std::string& entity_id);
    CommandResult remove_strip(const std::string& entity_id);
    CommandResult stage_routing(const control_protocol::RoutingConfig& config);
    CommandResult commit_routing(bool approve_feedback);
    CommandResult discard_routing();
    CommandResult set_route_mute(const std::string& entity_id, bool muted);
    CommandResult select_output(const std::optional<std::string>& device_id);
    CommandResult set_return_mute(const std::string& entity_id, bool muted);
    /// 全体の目標レイテンシーを変え、受信側へ反映して保存する。
    CommandResult set_latency_target(double target_ms);
    // SRTP 外部出力（docs/adr/0040-srtp-external-output.md）。
    CommandResult set_external_output_config(const control_protocol::ExternalOutputConfig& config);
    CommandResult set_external_output_key(const std::string& text);
    CommandResult set_external_output_running(bool running);
    CommandResult test_external_output();
    CommandResult set_video_output_config(const control_protocol::VideoOutputConfig& config);
    CommandResult set_video_output_passphrase(const std::string& passphrase);
    // プラグイン（docs/adr/0042-plugin-insert.md）。
    CommandResult rescan_plugins();
    CommandResult midi_panic();
    CommandResult open_plugin_editor(const std::string& insert_id);
    CommandResult reload_plugin(const std::string& insert_id);
    CommandResult set_plugin_trusted(const std::string& plugin_id, bool trusted);
    // 録音とメディアプレイヤー（docs/adr/0043-recording-and-media-player.md）。
    /// 録音の設定を変え、変わったら保存する。
    CommandResult set_recorder_config(const control_protocol::RecorderConfig& config);
    /// 録る対象の表示名を引く関数。
    [[nodiscard]] MediaDesk::SourceLabel recording_label() const;
    /// メディアプレイヤーの流す先を確かめる関数。
    [[nodiscard]] MediaDesk::TargetCheck media_target() const;
    // 映像の番組（docs/adr/0046-video-architecture.md）。
    [[nodiscard]] bool is_video_source(const std::string& id) const;
    [[nodiscard]] bool is_video_scene(const std::string& id) const;
    CommandResult apply_video(const std::string& id, const control_protocol::AddVideoSource& body);
    CommandResult apply_video(const std::string& id, const control_protocol::SetVideoSource& body);
    CommandResult apply_video(const std::string& id,
                              const control_protocol::RemoveVideoSource& body);
    CommandResult apply_video(const std::string& id, const control_protocol::AddVideoScene& body);
    CommandResult apply_video(const std::string& id, const control_protocol::SetVideoScene& body);
    CommandResult apply_video(const std::string& id,
                              const control_protocol::RemoveVideoScene& body);
    CommandResult apply_video(const std::string& id, const control_protocol::SetProgramScene& body);
    CommandResult apply_video(const std::string& id, const control_protocol::SetVideoCanvas& body);
    CommandResult apply_video(const std::string& id, const control_protocol::SetVideoPreview& body);
    CommandResult apply_video(const std::string& id,
                              const control_protocol::RestartVideoProcess& body);
    /// 適用できたら設定を保存し、結果をそのまま返す。
    CommandResult saved(CommandResult result);
    void handle_gain(const control_protocol::SetGain& command);
    void handle_route_gain(control_protocol::RouteLevel& level,
                           const control_protocol::SetGain& command);

    HostContext& ctx_;
    RequestDeduplicator requests_{kRememberedRequestIds};
    /// Master の SetGain の順序の判定。古い seq の値で戻さないため。
    GainSequenceGate master_gain_order_;
    /// バスとセンドの SetGain の順序の判定（entity_id ごと）。
    std::map<std::string, GainSequenceGate> route_gain_order_;
};

}  // namespace vocroz::session
