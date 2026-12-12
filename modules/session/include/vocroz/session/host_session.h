// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッション管理。pa-engine の中で、UI からのコマンド、子機からの制御メッセージ、
// 接続と出力デバイスの変化を受け取り、セッションの状態の正（エンジン主権）を保持する。
//
// 責務:
// - セッション、接続、出力デバイスの状態機械を進める（src/state/）
// - 招待の発行、期限切れでの発行し直し、失効と、申請の招待トークンの照合
// - 承認と拒否、再接続トークンによる同じストリップへの復帰、全員 LOST での READY への復帰
// - コマンドの適用（revision の競合の拒否、重複した request_id の無視）と認可
// - 初期ミュートと、出力デバイスの抜去時の Master の SAFETY ミュート
// - 出力デバイスの選択（保存したデバイスだけを開き、ほかのデバイスへフォールバックしない）
// - SRTP 外部出力の設定と鍵の保存、送信の開始と停止、接続テスト（起動時は必ず止めて始める）
// - プラグインの挿入と音源（VSTi）の読み込みと破棄の依頼、読み込みの済んだもののグラフへの反映
// - MIDI の経路が参照する MIDI デバイスだけを開く依頼と、オペレーターの Panic
// - 映像の番組（ソース、シーン、番組のシーン）の編集と保存、ソースの喪失の反映
// 副作用（ミキサー、接続、ランデブーサーバー、設定、UI への通知）はすべてポート経由で行う。
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/identifiers.h"
#include "vocroz/session/plugin_description.h"
#include "vocroz/session/plugin_scan_record.h"
#include "vocroz/session/ports/external_output_control.h"
#include "vocroz/session/ports/media_library.h"
#include "vocroz/session/ports/media_player_control.h"
#include "vocroz/session/ports/midi_input_control.h"
#include "vocroz/session/ports/mixer_control.h"
#include "vocroz/session/ports/output_device_control.h"
#include "vocroz/session/ports/peer_link.h"
#include "vocroz/session/ports/playout_control.h"
#include "vocroz/session/ports/plugin_loader.h"
#include "vocroz/session/ports/plugin_rack.h"
#include "vocroz/session/ports/plugin_scan_control.h"
#include "vocroz/session/ports/recorder_control.h"
#include "vocroz/session/ports/rendezvous_client.h"
#include "vocroz/session/ports/secret_store.h"
#include "vocroz/session/ports/secure_random.h"
#include "vocroz/session/ports/settings_store.h"
#include "vocroz/session/ports/ui_event_sink.h"
#include "vocroz/session/ports/video_process_control.h"
#include "vocroz/session/settings.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/source_status.h"

namespace vocroz::session {

/// 親機のセッション管理。
/// スレッド安全性: すべてのメンバー関数をコントロールスレッドからだけ呼ぶ。
/// オーディオスレッドとネットワーク受信スレッドからの通知は、コンポジションルートが
/// コントロールスレッドへ移してから渡す。
class HostSession {
public:
    /// 親機の固定の設定。
    struct Config {
        /// 親機の Noise の静的公開鍵。招待に含める。
        HostPublicKey host_public_key{};
        /// 招待 URL の基点（ランデブーサーバーの URL。例: "https://vocroz.example"）。
        std::string invite_base_url;
        /// 設定にメディアフォルダがないときの、録音の保存先とプレイヤーのライブラリの場所
        /// （docs/adr/0043-recording-and-media-player.md）。
        std::string default_media_folder;
    };

    /// 注入するポート。ライフタイムはコンポジションルートが保証する（AGENTS.md 4.3）。
    struct Ports {
        UiEventSink& ui;
        MixerControl& mixer;
        OutputDeviceControl& outputs;
        PeerLink& peers;
        RendezvousClient& rendezvous;
        SettingsStore& settings;
        SecureRandom& random;
        const common::Clock& clock;
        common::Logger& logger;
        PlayoutControl& playout;
        /// SRTP 外部出力の送信（docs/adr/0040-srtp-external-output.md）。
        ExternalOutputControl& external_output;
        /// SRTP 外部出力の鍵の保存先。
        SecretStore& secrets;
        /// 挿入のプラグインの読み込みと破棄（docs/adr/0042-plugin-insert.md）。
        PluginRack& plugins;
        /// プラグインのスキャンし直しの依頼（docs/adr/0042-plugin-insert.md）。
        PluginScanControl& plugin_scan;
        /// マルチトラック録音（docs/adr/0043-recording-and-media-player.md）。
        RecorderControl& recorder;
        /// メディアプレイヤー。
        MediaPlayerControl& media_player;
        /// メディアフォルダの一覧。
        MediaLibrary& media_library;
        /// 映像のプロセスの起動の依頼（docs/adr/0046-video-architecture.md）。
        VideoProcessControl& video_process;
        /// MIDI デバイスの選択と Panic（docs/adr/0056-instrument-and-midi-routing.md）。
        MidiInputControl& midi_inputs;
    };

    /// @param config 固定の設定
    /// @param ports  注入するポート
    HostSession(Config config, Ports ports);
    ~HostSession();

    HostSession(const HostSession&) = delete;
    HostSession& operator=(const HostSession&) = delete;

    /// 設定を読み、初期状態（Master ミュート、セッションなし）をミキサーへ反映する。
    /// 設定が読めなくても既定値で始める。ミュートは保存しないので、前回音が出ていても必ず
    /// ミュートから始まる。保存した出力デバイスがあればそのデバイスだけを開き、開けなければ
    /// 未選択のままにする。起動時に 1 回だけ呼ぶ。
    void start();

    /// UI からのメッセージを適用する。応答とイベントは UiEventSink へ送る。
    /// 離散コマンドは、重複した request_id なら何も返さず無視し、対象がなければ NOT_FOUND、
    /// revision が違えば REVISION_CONFLICT、親機で適用できないか今の状態では適用できなければ
    /// INVALID_STATE で拒否する。
    /// @param message control-protocol のデコーダーで検証済みのメッセージ
    void handle_ui_message(const control_protocol::UiToEngineMessage& message);

    /// 招待の登録の結果を受け取る。
    /// @param token  登録を要求した招待トークン（古い要求の結果を見分けるため）
    /// @param result 登録の結果
    void on_invite_registered(
        const InviteToken& token,
        const common::Result<RegisteredInvite, control_protocol::ErrorCode>& result);

    /// 子機との鍵交換が成り立ち、新しい接続ができた。参加の申請も再接続の申請も届かないまま
    /// 期限（10 秒）が過ぎた接続は tick() で閉じる。申請の届いていない接続が上限（16）を超えたら、
    /// いちばん古いものをすぐに閉じる。どちらも PeerLink::close() で閉じ、承認待ちと参加者には
    /// 影響しない（docs/adr/0055-unrequested-peer-limits.md）。
    /// @param peer 新しい接続
    void on_peer_connected(PeerHandle peer);

    /// 子機から制御メッセージが届いた。形式が不正か、子機から親機への種別でなければ捨てる。
    /// 子機は自分の状態の通知しか送れず、Master や他のチャンネルを操作する手段はない。
    /// @param peer    届いた接続
    /// @param message 制御メッセージの本文
    void on_peer_message(PeerHandle peer, std::span<const std::uint8_t> message);

    /// 承認した接続の経路が確立し、メディアを受け付け始めた（CONNECTING → CONNECTED）。
    /// @param peer 接続
    void on_peer_established(PeerHandle peer);

    /// 承認した接続の経路を確立できなかった（CONNECTING → FAILED、UNREACHABLE）。
    /// @param peer 接続
    void on_peer_path_failed(PeerHandle peer);

    /// 接続から 5 秒受信が途絶えた（→ RECONNECTING）。
    /// @param peer 接続
    void on_peer_timeout(PeerHandle peer);

    /// 途絶えていた接続から、またパケットが届いた（RECONNECTING → CONNECTED）。
    /// @param peer 接続
    void on_peer_resumed(PeerHandle peer);

    /// 接続が閉じられた（→ LOST。ストリップは残す）。
    /// @param peer 接続
    void on_peer_closed(PeerHandle peer);

    /// 接続の信号状態が変わった。CONNECTED のときだけ反映する。
    /// @param peer  接続
    /// @param state 新しい信号状態
    void on_signal_state(PeerHandle peer, control_protocol::SignalState state);

    /// 使用中の出力デバイスが消えた。出力を閉じ、Master を SAFETY でミュートし、
    /// 他のデバイスへは切り替えない。オペレーターが SelectOutput で選び直すまで LOST のまま。
    void on_output_device_lost();

    /// エンジンの致命的な異常を知らせる。セッションを ERROR にし、Master を SAFETY でミュートする。
    /// @param code 原因
    void on_engine_fault(control_protocol::ErrorCode code);

    /// SRTP 外部出力の接続テストが終わった。接続テスト中でなければ（止めた後に届いた古い結果）
    /// 無視する。
    /// @param result 結果
    void on_external_output_test_finished(control_protocol::ExternalOutputResult result);

    /// 挿入に使えるプラグインの一覧と、読み込み不可のファイルを置き換える。ステージング中の構成は
    /// 検証し直す。一覧の世代を進め、UI へプラグインの状態と一覧のページを送る。
    /// 保存した挿入を戻すため、start() の前にも呼ぶ（保存したスキャンの記録から作った一覧で）。
    /// 識別子か表示用の文字列が control-protocol の上限を超えるプラグインは、一覧に載せない。
    /// @param plugins 読み込めるプラグイン（PluginCatalog::available_plugins()）
    /// @param blocked 読み込み不可のファイルの記録（status が kScanned でないもの）
    void set_available_plugins(std::vector<PluginDescription> plugins,
                               std::span<const PluginScanRecord> blocked = {});

    /// プラグインのスキャン中かどうかを受け取り、変わったら UI に知らせる。
    /// @param scanning スキャン中なら true
    void set_plugin_scanning(bool scanning);

    /// 挿入のプラグインのエディターを開けなかった。UI に通知（plugin_editor_failed）を送る。
    /// PluginRack::open_editor() の結果。
    /// @param insert_id 挿入の entity_id。もう外した挿入なら何もしない
    void on_plugin_editor_failed(const std::string& insert_id);

    /// 挿入のプラグインの状態を取った。PluginRack::capture_states() の結果。保存するルーティングに
    /// ある挿入の状態だけを、保存してある状態に重ねて保存する（docs/adr/0042-plugin-insert.md）。
    /// pa-engine は終了の前にも、すべての挿入の状態を取ってこれに渡す。
    /// @param states 取れた状態
    void on_plugin_states_captured(std::vector<SavedPluginState> states);

    /// 挿入のプラグインの読み込みが済んだ。PluginRack::load() の結果。
    /// 成功したら、その挿入を通る経路をつないだグラフに差し替える。失敗したら経路を無音のままにする。
    /// 外したか挿し直した挿入の、遅れて届いた結果は捨てる。
    /// @param insert_id 挿入の entity_id
    /// @param ticket    PluginRack::load() に渡した番号
    /// @param result    グラフに渡す処理（null にならない）。失敗なら理由
    void on_plugin_loaded(
        const std::string& insert_id, PluginLoadTicket ticket,
        common::Result<std::shared_ptr<audio_core::PluginProcessor>, PluginLoadError> result);

    /// 今つながっている MIDI 入力デバイスの一覧が変わった。SessionInfo の midi_devices を置き換え、
    /// 変わったら UI に知らせる。観測値なので revision は進めない。kMaxMidiDevices
    /// 件を超えたぶんと、 ID か名前が control-protocol の上限を超えるデバイスは載せない
    /// （docs/adr/0056-instrument-and-midi-routing.md）。
    /// @param devices 今つながっているデバイス
    void on_midi_devices_listed(std::vector<control_protocol::MidiDevice> devices);

    /// 映像のプロセスから、ソースの取り込みの状態が届いた（docs/adr/0046-video-architecture.md）。
    /// 失われたら（kLost）ソースを LOST にして通知（video_source_lost）を出し、そのソースの
    /// レイヤーは何も描かない。ほかの対象へは切り替えず、オペレーターが選び直すまで LOST のまま。
    /// @param source_id ソースの ID。削除済みのソースなら何もしない
    /// @param event     取り込みの状態の変化
    void on_video_source_event(const std::string& source_id, video::SourceStatusEvent event);

    /// 映像のプロセスから録画の知らせが届いた（docs/adr/0046-video-architecture.md）。今の録画の
    /// ものなら、止まった（OK）か失敗したかを video_recorder に反映し、失敗なら通知を出す。
    void on_video_recording_report(const video::VideoRecordingReport& report);

    /// 映像のプロセスから、異常終了で残った録画の復旧の結果が届いた。通知
    /// （video_recording_recovered か video_recording_unrecoverable）を出す。
    void on_video_recovery_report(const video::VideoRecoveryReport& report);

    /// 映像のプロセスの状態が変わった。録画中か、ファイルを閉じ終える前に、動いていた映像のプロセスが
    /// 止まったら、録画を PROCESS_FAILED で止めて通知を出し、次に接続したときに復旧を求める。
    void on_video_process_state(control_protocol::VideoProcessState state);

    /// 映像のプロセスから外部出力の知らせが届いた（docs/adr/0046-video-architecture.md）。今の求めの
    /// ものなら video_output の状態と結果に反映し、失敗と接続テストの結果は通知を出す。
    void on_video_stream_report(const video::VideoStreamReport& report);

    /// 録画と録音のファイルを置くメディアフォルダ（UTF-8）。設定がなければ既定のフォルダ。
    /// 起動時に、異常終了で閉じられなかった録画を探すのに使う。
    [[nodiscard]] std::string media_folder() const;

    /// 異常終了で閉じられなかった録画の復旧を、映像のプロセスに求める（起動時に、メディアフォルダの
    /// 目印から見つけたもの）。映像のプロセスが止まっていれば起動する。結果は
    /// on_video_recovery_report() で届き、通知を出す。
    /// @param paths
    /// 録画のファイルの絶対パス（UTF-8）。空なら何もしない（映像のプロセスも起動しない）
    void recover_video_recordings(const std::vector<std::string>& paths);

    /// 映像のプロセスが起動し直した。すべてのソースを PENDING
    /// に戻し、保存した識別子で探し直させる。
    void on_video_process_restarted();

    /// 現在の招待を失効させ、新しい招待を発行する（招待の手動の失効）。
    /// READY と ACTIVE のときだけ効く。
    void revoke_invite();

    /// 時刻で決まる処理（招待の期限、再接続の猶予、申請までの期限）を進め、処理中に失敗したプラグインを拾う。
    /// 100 ms〜1 s の間隔で呼ぶ。
    void tick();

    /// 親機モードの全状態を返す（UI の接続時のスナップショットと同じ内容）。
    [[nodiscard]] control_protocol::MixerSnapshot snapshot() const;

private:
    // 状態と処理の本体は src/ の型（状態機械、参加者の一覧、招待の記録、制御メッセージ）に
    // 依存するので、公開ヘッダーに出さないよう実装の中に閉じ込める。
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace vocroz::session
