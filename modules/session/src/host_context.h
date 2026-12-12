// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッションの状態と、状態の遷移に伴う共通の副作用。
// UI
// のコマンド（HostCommandHandler）と子機からの通知（HostPeerHandler）の両方が同じ状態を変えるので、
// 正となる状態と「遷移したら何をするか」をここ 1 か所に置き、両者から使う。
#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/events.h"
#include "vocroz/session/host_session.h"
#include "vocroz/session/settings.h"

#include "external_output_book.h"
#include "invite_book.h"
#include "media_desk.h"
#include "participant_registry.h"
#include "plugin_insert_book.h"
#include "plugin_status_book.h"
#include "routing_book.h"
#include "session_constants.h"
#include "state/connection_state_machine.h"
#include "state/output_device_state_machine.h"
#include "state/session_state_machine.h"
#include "video_desk.h"
#include "video_output_desk.h"
#include "video_recorder_desk.h"
#include "wire/peer_messages.h"

namespace vocroz::session {

/// 招待の登録に失敗したとき、次に発行し直すまでの間隔。
/// ランデブーサーバーが止まっている間に、tick() のたびに要求を送り続けないため。
inline constexpr std::chrono::seconds kInviteRetryInterval{10};

/// フェーダーの値を親機のフェーダーの範囲（-∞〜+10 dB）に収める。
/// 下限（-60 dB）は control-protocol のデコーダーが検証済み。
[[nodiscard]] inline control_protocol::GainDb clamp_fader(control_protocol::GainDb gain) noexcept {
    if (gain && *gain > kMaxFaderGainDb) {
        return kMaxFaderGainDb;
    }
    return gain;
}

/// 通知の文言に入れる参加者の呼び名。名前が空なら短い識別 ID で呼ぶ。
[[nodiscard]] inline const std::string& label(
    const control_protocol::ChannelStrip& strip) noexcept {
    return strip.name.empty() ? strip.short_id : strip.name;
}

/// 親機のセッションの状態と、共通の副作用。
/// 内部の型なので、状態はメンバー変数として公開し、HostSession の各部分から直接読み書きする。
/// スレッド安全性: コントロールスレッドからだけ使う。
struct HostContext {
    HostContext(HostSession::Config config, HostSession::Ports ports);

    // --- 状態の遷移 ---

    /// セッション状態を進める。受け付けないイベントなら false。
    bool advance_session(state::SessionEvent event);

    /// 出力デバイスの状態を進める。受け付けないイベントなら false。
    bool advance_output(state::OutputDeviceEvent event);

    /// 参加者の接続状態を進め、それに伴う値（信号状態、猶予の起点、原因）をそろえて UI に知らせる。
    /// 接続状態は観測値なので revision は進めない。受け付けないイベントなら false。
    bool advance_connection(Participant& participant, state::ConnectionEvent event);

    /// 参加者のすべてのストリップ（子機のすべての入力）の接続状態を進める。
    /// 接続状態は子機ごとの値なので、同じ子機のストリップはそろえて進める。
    /// @param participant 参加者のストリップのどれか
    /// @return 受け付けたら true。受け付けないイベントなら false
    bool advance_participant(Participant& participant, state::ConnectionEvent event);

    /// CONNECTED か RECONNECTING の参加者の有無で、READY と ACTIVE を切り替える。
    void update_session_activity();

    /// 参加の申請を受け付ける状態（READY か ACTIVE）なら true。
    [[nodiscard]] bool accepting_joins() const noexcept;

    // --- 副作用 ---

    /// 新しい招待を作り、ランデブーサーバーへ登録を要求する。
    void issue_invite();

    /// 現在の招待をサーバーでも失効させ、新しい招待の発行を始める（招待の手動の失効）。
    /// 招待 URL は新しい招待の登録が済むまで空にする。UI への通知は呼び出し側で行う。
    void replace_invite();

    /// 招待を失効させ、すべての子機を切断し、ストリップを片付けて設定を保存する。挿入のプラグインの
    /// 状態も取って保存する（セッションの終了時の保存、docs/adr/0042-plugin-insert.md）。
    void teardown();

    /// Master をミュートする。理由が変わるだけでも revision を進め、古い表示に基づく解除を
    /// REVISION_CONFLICT で拒否できるようにする。
    void mute_master(control_protocol::MasterMuteReason reason);

    /// 開いている出力デバイスを閉じ、出力デバイスを未選択（NONE）にする。
    void close_output();

    /// 開いている出力デバイスを閉じてから、指定したデバイスを開く。開けたら設定に保存する。
    /// 開けなければ未選択（NONE）のままにし、保存した設定は変えない。UI には知らせない。
    /// @param device_id デバイスの永続 ID
    /// @return 開けたら true
    bool open_output(const std::string& device_id);

    /// 適用中のルーティングの MIDI の経路が参照するデバイスだけを開くよう求める。適用中の構成が
    /// 変わるたびに呼ぶ（docs/adr/0056-instrument-and-midi-routing.md）。
    void sync_midi_devices();

    /// 選べる出力デバイスの一覧を列挙し直す。UI には知らせない。
    void refresh_output_devices();

    /// 設定を保存する。失敗はログに残して続行する。
    void save_settings();

    /// 保存するルーティング（settings.routing）の挿入のうち、読み込みの済んだものの状態を取るよう
    /// PluginRack に依頼する。結果は store_plugin_states() で保存する。save_settings() の後に呼ぶ。
    /// 取る挿入がなくても、保存しなくなった挿入の状態はここで消す。
    void capture_plugin_states();

    /// 取ったプラグインの状態を、保存してある状態に重ねて保存する。保存するルーティングにない挿入の
    /// 状態と、上限より大きい状態は保存しない。変わらなければ書かない。
    /// @param captured PluginRack::capture_states() の結果
    void store_plugin_states(std::vector<SavedPluginState> captured);

    /// 申請を拒否して接続を閉じる。
    void deny(PeerHandle peer, control_protocol::ErrorCode reason);

    /// 参加者と接続の結び付きを解き、接続を閉じる。ストリップと再接続トークンは残す。
    /// 同じ子機のほかのストリップの結び付きも解く。
    void release_peer(Participant& participant);

    /// 参加者の接続のメディアを受け付け、入力ごとにストリップへ流すよう PeerLink に渡す。
    /// 入力の申告が変わるたびに呼び、流し込み先の対応を置き換える。
    /// @param peer           接続
    /// @param participant_id 参加者
    void admit_streams(PeerHandle peer, const std::string& participant_id);

    /// 参加者のストリップと、それを参照するミキサーと UI とルーティングを、すべて片付ける。
    /// @param participant_id 参加者
    void remove_participant_strips(const std::string& participant_id);

    /// ストリップを 1 本片付ける（ミキサーと UI とルーティングを含む）。
    /// @param strip_id 片付けるストリップ
    void remove_strip(const std::string& strip_id);

    /// ストリップを削除したあと、そのストリップを参照するルーティングを片付ける。
    /// 適用中の構成が変わったらミキサーへ適用し直し、UI にルーティングを知らせる。
    /// @param strip_id 削除したストリップ。registry からは取り除き済みであること
    void forget_strip_in_routing(const std::string& strip_id);

    /// ステージング中のルーティングを検証し直し、ミキサーへ適用して適用中にする。UI
    /// には知らせない。
    /// @param approve_feedback オペレーターが遅延ノードを通るループを承認した
    /// @return 適用できなければ INVALID_STATE（構成の問題、承認がない）か ENGINE_ERROR（ミキサーが
    ///         受け付けない）。どちらの場合も今のグラフとステージングをそのまま残す
    [[nodiscard]] common::Result<void, control_protocol::ErrorCode> commit_staged_routing(
        bool approve_feedback);

    /// 適用中のルーティングを、今の読み込みの状態でミキサーへ適用し直す。
    /// 構成が変わらずに、挿入の読み込みが済んだときや、参照を取り除いたときに使う。
    /// @param context 失敗したときにログに残す場面
    void reapply_routing(const char* context);

    /// 適用中のルーティングの挿入に合わせて、プラグインの読み込みと破棄を依頼し、挿入の状態を
    /// UI に知らせる。適用中の構成を変えてミキサーへ適用したあとに呼ぶ。
    void reconcile_inserts();

    /// 保存したルーティングの構成を起動時に戻す。問題のない構成はそのまま適用し、バスとセンドは
    /// 保存したフェーダーの値とミュートで始める。承認の要るループがあればステージングに置いて
    /// オペレーターの承認を待ち、問題のある構成は戻さない（docs/adr/0033-routing-persistence.md）。
    void restore_routing();

    /// 全体の目標レイテンシーを受信側へ反映し、セッションの状態と設定に記録する。
    /// UI への通知と保存は呼び出し側が行う。
    /// @param target_ms 目標（ms）。範囲は検証済みであること
    void apply_latency_target(double target_ms);

    /// プラグインの表示名。一覧になければ識別子を返す。
    [[nodiscard]] std::string plugin_name(const std::string& plugin_id) const;

    /// 今あるチャンネルストリップの entity_id。ルーティングの検証に使う。
    [[nodiscard]] std::vector<std::string> strip_ids() const;

    /// 返送モニターの今の状態を、参加者の接続の送信側と子機へ知らせる。
    /// 返送は子機 1 台に 1
    /// 本で、同じ子機のストリップはすべて同じ状態を持つので、どれを渡してもよい。
    /// 承認と再接続で接続を受け付けたとき（JoinApproved
    /// より前）と、ミュートを切り替えたときに呼ぶ。 接続がなければ何もしない。
    void sync_return(const Participant& participant);
    /// Master か、適用中のルーティングのバスなら true。
    [[nodiscard]] bool is_master_or_bus(const std::string& entity_id) const;
    /// 送り出すバスとして使える entity_id（Master か、適用中のルーティングのバス）なら true。
    [[nodiscard]] bool is_external_output_source(const std::string& entity_id) const;
    /// 録れる対象（ストリップ、Master、適用中のルーティングのバス）の表示名。録れなければ
    /// std::nullopt。録音のファイル名に使う。
    [[nodiscard]] std::optional<std::string> recording_label(const std::string& entity_id) const;
    /// 適用中のルーティングが変わったあと、メディアプレイヤーの流す先と録音の対象を確かめ直す。
    void sync_media_with_routing();
    /// 保存した SRTP 外部出力の設定と鍵を戻す。送信は止めたまま。起動時に 1 回だけ呼ぶ。
    void restore_external_output();
    /// 保存した映像の外部出力の設定と passphrase を戻す（起動時に 1 回）。止めたまま。
    void restore_video_output();
    /// SRTP 外部出力の送り出すバスがルーティングから消えていたら、送信を止めて知らせる。
    /// 適用中のルーティングが変わるたびに呼ぶ。
    void stop_external_output_without_source();
    /// 子機へ制御メッセージを送る。
    void send(PeerHandle peer, const wire::HostToClientMessage& message);

    // --- UI への通知 ---

    void publish_session();
    void publish_master();
    void publish_channel(const Participant& participant);
    void publish_pending();
    void publish_routing();
    void publish_route_level(const control_protocol::RouteLevel& level);
    void publish_external_output();
    /// プラグインのスキャンと挿入の状態を送る（plugins_updated）。
    void publish_plugins();
    /// プラグインの一覧のページを、今の世代で先頭から順に送る（plugin_catalog_page）。
    void publish_plugin_catalog();
    void notice(control_protocol::NoticeSeverity severity, const char* code,
                const std::string& name);
    void log(common::LogLevel level, const char* message);

    /// 親機モードの全状態を返す。
    [[nodiscard]] control_protocol::MixerSnapshot snapshot() const;

    HostSession::Config config;
    HostSession::Ports ports;
    HostSettings settings;
    /// 保存してある挿入のプラグインの状態。読み込むときに戻す（docs/adr/0042-plugin-insert.md）。
    std::vector<SavedPluginState> plugin_states;
    control_protocol::SessionInfo session;
    control_protocol::MasterStrip master;
    RendezvousId rendezvous_id{};
    /// 招待の登録に失敗したあと、次に発行し直してよい時刻。
    std::optional<common::Clock::TimePoint> next_issue_at;
    InviteBook invites;
    ParticipantRegistry registry;
    RoutingBook routing;
    PluginInsertBook inserts;
    PluginStatusBook plugin_status;
    ExternalOutputBook external_output;
    MediaDesk media;
    /// 映像の番組（docs/adr/0046-video-architecture.md）。
    VideoDesk video;
    /// 番組の映像の録画。
    VideoRecorderDesk video_recorder;
    /// 映像の外部出力。
    VideoOutputDesk video_output;
};

}  // namespace vocroz::session
