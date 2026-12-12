// SPDX-License-Identifier: AGPL-3.0-only
//
// エンジンが UI に知らせる状態の DTO。スナップショットと差分イベントの中身になる。
// 正となる状態はエンジンだけが持ち、UI はこれを受け取って表示するだけにする（エンジン主権）。
//
// revision は entity ごとの版で、コマンドで変更できる値が変わったときだけ進む。
// エンジンが観測して変わるだけの値（接続状態、信号状態など）の変化では進まない
// （docs/adr/0015-control-protocol-messages.md）。
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "vocroz/control_protocol/constants.h"
#include "vocroz/control_protocol/states.h"

namespace vocroz::control_protocol {

/// entity の版。0 から kMaxCounter まで。
using Revision = std::uint64_t;

/// 連続値のコマンドのシーケンス番号。entity ごとに UI が振り、大きいほうを後勝ちにする。
using Sequence = std::uint64_t;

/// ゲイン（dB）。std::nullopt は -∞ dB を表す（JSON では null）。
/// -∞ dB は音量値であり、ミュートとは別に扱う。
using GainDb = std::optional<double>;

/// 親機で選べる出力デバイス。
struct OutputDevice {
    /// デバイス固有の永続 ID（エンドポイント ID）。
    std::string id;
    std::string name;

    friend bool operator==(const OutputDevice&, const OutputDevice&) = default;
};

/// MIDI 入力デバイス。親機では MIDI の経路のソースに、子機では親機へ送る MIDI の入力に選ぶ。
struct MidiDevice {
    /// ポートの永続 ID。抜き差しや再起動をまたいで同じポートを指す。
    std::string id;
    std::string name;

    friend bool operator==(const MidiDevice&, const MidiDevice&) = default;
};

/// 親機のセッション全体の状態。ステータス帯に表示する。
struct SessionInfo {
    std::string entity_id;
    Revision revision = 0;
    /// セッション名。IDLE では空。
    std::string name;
    SessionState state = SessionState::kIdle;
    /// ERROR のときの原因。
    std::optional<ErrorCode> error_code;
    /// 招待 URL。READY と ACTIVE のときだけ値を持つ。
    std::optional<std::string> invite_url;
    OutputDeviceState output_device_state = OutputDeviceState::kNone;
    /// OPEN のときのデバイス名。
    std::optional<std::string> output_device_name;
    /// 選択中の出力デバイスの ID。NONE では std::nullopt。LOST では抜けたデバイスの ID を残す
    /// （挿し直したデバイスを選び直しやすくするため）。
    std::optional<std::string> output_device_id;
    /// 選べる出力デバイス。UI の接続時と、選択や抜去のときにエンジンが列挙し直す。
    std::vector<OutputDevice> output_devices;
    /// 全体の目標レイテンシー（ms）。受信するすべてのストリームのジッターバッファの深さの上限で、
    /// オペレーターが回線の状態に応じて選ぶ。
    double latency_target_ms = 20.0;
    /// 今つながっている MIDI 入力デバイス（kMaxMidiDevices 件まで）。エンジンが周期的に列挙し直し、
    /// 変わったときに送る。観測値なので revision は進めない
    /// （docs/adr/0056-instrument-and-midi-routing.md）。
    std::vector<MidiDevice> midi_devices;

    friend bool operator==(const SessionInfo&, const SessionInfo&) = default;
};

/// 入力チャンネルストリップ 1 本の状態。並び順はエンジンが決め、UI は並べ替えない。
struct ChannelStrip {
    std::string entity_id;
    Revision revision = 0;
    /// ストリップに固定された参加者。LOST からの再接続でも変わらない。
    std::string participant_id;
    std::string name;
    /// 参加者を見分けるための短い識別 ID（例: "#08"）。
    std::string short_id;
    /// PENDING にはならない（PENDING の参加者はストリップを持たないため）。
    ConnectionState connection_state = ConnectionState::kConnecting;
    /// connection_state が CONNECTED のときだけ値を持つ。
    std::optional<SignalState> signal_state;
    /// 子機側の送信ミュート。親機からは解除できない。初期ミュートの要件により既定値は true。
    bool send_muted = true;
    /// 親機側のチャンネルミュート。初期ミュートの要件により既定値は true。
    bool channel_muted = true;
    GainDb gain_db = 0.0;
    /// FAILED のときの原因。
    std::optional<ErrorCode> error_code;
    /// 子機の入力の種類。1 台の子機の入力ごとに 1 本のストリップになる。
    InputSourceKind source_kind = InputSourceKind::kMicrophone;
    /// 入力のチャンネル数（1 か 2）。2 はステレオのストリップ。
    std::uint8_t channel_count = 1;
    /// 同じ子機の同じ種類の入力の中での番号（1 から）。「マイク 2」のような表示に使う。
    std::uint8_t source_number = 1;
    /// 親機から子機への返送モニター（Minus-Me）のミュート。ミュート中は返送の送信を止める。
    /// 設定と解除は親機だけができる。返送は初期値で OFF なので既定値は true
    /// （docs/adr/0036-return-monitor.md）。
    bool return_muted = true;

    friend bool operator==(const ChannelStrip&, const ChannelStrip&) = default;
};

/// Master ストリップの状態。
struct MasterStrip {
    std::string entity_id;
    Revision revision = 0;
    GainDb gain_db = 0.0;
    /// 初期ミュートの要件により既定値は true。
    bool master_muted = true;
    /// master_muted が true のときの理由。
    std::optional<MasterMuteReason> master_mute_reason = MasterMuteReason::kOperator;

    friend bool operator==(const MasterStrip&, const MasterStrip&) = default;
};

/// 承認待ちの参加者。承認するとストリップが作られ、この entity は消える。
struct PendingParticipant {
    std::string entity_id;
    Revision revision = 0;
    std::string name;
    std::string short_id;

    friend bool operator==(const PendingParticipant&, const PendingParticipant&) = default;
};

/// ルーティングのバス（ユーザーバス、キューバス）。ステレオで、フェーダーとミュートを持つ。
/// entity_id は "bus-" で始める（ストリップなどエンジンが振る ID と衝突させないため）。
struct RoutingBus {
    std::string entity_id;
    std::string name;
    BusKind kind = BusKind::kUser;

    friend bool operator==(const RoutingBus&, const RoutingBus&) = default;
};

/// 追加の物理出力。メインの出力（Master の出力先）とは別に、同じ出力デバイスの別のチャンネルの組へ
/// 書き出す。entity_id は "out-" で始める。
struct RoutingOutput {
    std::string entity_id;
    std::string name;
    /// 書き出す先頭のチャンネル（0 始まり）。ステレオなので device_channel と次のチャンネルに書く。
    std::uint64_t device_channel = 0;

    friend bool operator==(const RoutingOutput&, const RoutingOutput&) = default;
};

/// センド（ノードからノードへの結線）。フェーダー（センドレベル）とミュートを持つ。
/// entity_id は "send-" で始める。ストリップから Master と、Master からメインの出力への結線は
/// 暗黙にあるので、センドには書かない。
struct RoutingSend {
    std::string entity_id;
    /// 送り元のノード（ストリップ、"master"、バス、遅延ノード）の entity_id。
    std::string from;
    /// 送り先のノード（"master"、バス、出力、遅延ノード）の entity_id。
    std::string to;
    SendTap tap = SendTap::kPostFader;

    friend bool operator==(const RoutingSend&, const RoutingSend&) = default;
};

/// フィードバック経路の遅延ノード。ループを通してよい唯一のノード。entity_id は "delay-" で始める。
struct RoutingDelay {
    std::string entity_id;
    double delay_ms = 0.0;

    friend bool operator==(const RoutingDelay&, const RoutingDelay&) = default;
};

/// 入力ストリップの手動ディレイ。書かれていないストリップは 0 ms。
struct InputDelay {
    std::string strip_id;
    double delay_ms = 0.0;

    friend bool operator==(const InputDelay&, const InputDelay&) = default;
};

/// プラグインの挿入。entity_id は "fx-" で始める。同じ挿す先の挿入は、一覧の順に直列につなぐ
/// （docs/adr/0042-plugin-insert.md）。
struct RoutingInsert {
    std::string entity_id;
    /// 挿す先（ストリップ、"master"、バス）の entity_id。ストリップはフェーダーの前に、
    /// Master とバスは後段のすべての前に挿す。
    std::string target;
    /// 挿すプラグインの識別子（プラグインの一覧の plugin_id）。
    std::string plugin_id;

    friend bool operator==(const RoutingInsert&, const RoutingInsert&) = default;
};

/// 音源（VSTi）。entity_id は "inst-" で始める。VSTi の音は、音源の段（バスと同じフェーダー、
/// ミュート、メーター）を通って流す先へ流れる。音源の段のフェーダーとミュートは RouteLevel で
/// 操作し、ミュートで始まる（docs/adr/0056-instrument-and-midi-routing.md）。
struct RoutingInstrument {
    std::string entity_id;
    /// 表示名。空ならプラグインの名前で示す。
    std::string name;
    /// VSTi の識別子（プラグインの一覧の plugin_id）。
    std::string plugin_id;
    /// 音を流す先（"master" かバスの entity_id）。
    std::string target;

    friend bool operator==(const RoutingInstrument&, const RoutingInstrument&) = default;
};

/// MIDI の経路（ソース → 音源の VSTi）。entity_id は "midi-" で始める
/// （docs/adr/0056-instrument-and-midi-routing.md）。
struct RoutingMidiRoute {
    std::string entity_id;
    MidiSourceKind source_kind = MidiSourceKind::kDevice;
    /// DEVICE なら MIDI 入力ポートの永続 ID（MidiDevice::id）、STRIP ならストリップの entity_id。
    std::string source_id;
    /// 送り先の音源の entity_id。
    std::string instrument;

    friend bool operator==(const RoutingMidiRoute&, const RoutingMidiRoute&) = default;
};

/// ルーティングの構成。UI がステージングし、エンジンが検証して適用する。
struct RoutingConfig {
    std::vector<RoutingBus> buses;
    std::vector<RoutingOutput> outputs;
    std::vector<RoutingSend> sends;
    std::vector<RoutingDelay> delays;
    std::vector<InputDelay> input_delays;
    std::vector<RoutingInsert> inserts;
    std::vector<RoutingInstrument> instruments;
    std::vector<RoutingMidiRoute> midi_routes;

    friend bool operator==(const RoutingConfig&, const RoutingConfig&) = default;
};

/// ステージングした構成の検証の結果。
struct RoutingCheck {
    /// 適用できない理由。std::nullopt なら適用できる（ループがあれば承認が要る）。
    std::optional<RoutingIssue> issue;
    /// 理由の原因になった entity_id。わかるときだけ値を持つ。
    std::optional<std::string> issue_entity_id;
    /// ループに含まれるノードの entity_id（昇順）。ルーティング画面で強調するために使う。
    std::vector<std::string> looped_entity_ids;
    /// 適用するにはオペレーターの承認が要る（遅延ノードを通るループだけがある）。
    bool needs_approval = false;

    friend bool operator==(const RoutingCheck&, const RoutingCheck&) = default;
};

/// ステージング中の構成と、その検証の結果。
struct StagedRouting {
    RoutingConfig config;
    RoutingCheck check;

    friend bool operator==(const StagedRouting&, const StagedRouting&) = default;
};

/// バス、音源、センドのフェーダーとミュート。entity_id はバス、音源、センドのもの。
/// 構成とは別の entity にし、フェーダーの操作でルーティング全体の revision を進めないようにする。
struct RouteLevel {
    std::string entity_id;
    Revision revision = 0;
    GainDb gain_db = 0.0;
    /// 初期ミュートの要件により既定値は true。新しいバスとセンドはミュートで作られる。
    bool muted = true;

    friend bool operator==(const RouteLevel&, const RouteLevel&) = default;
};

/// ルーティング全体の状態。entity_id は "routing"。
/// revision は、適用中の構成かステージング中の構成が変わったときに進む。
struct RoutingInfo {
    std::string entity_id;
    Revision revision = 0;
    /// 適用中の構成。
    RoutingConfig applied;
    /// 適用中の構成のループを、オペレーターが承認して適用したなら true。
    bool feedback_approved = false;
    /// ステージング中の構成。なければ std::nullopt。
    std::optional<StagedRouting> staged;
    /// 適用中の構成のバス、音源、センドのフェーダーとミュート。applied のバス、音源、センドの順に
    /// 並ぶ。
    std::vector<RouteLevel> levels;

    friend bool operator==(const RoutingInfo&, const RoutingInfo&) = default;
};

/// SRTP 外部出力の設定。鍵は秘密情報なので含めない（SetExternalOutputKey で別に渡す）。
struct ExternalOutputConfig {
    /// 宛先のホスト名か IP アドレス。空なら未設定。
    std::string host;
    /// 宛先の UDP ポート。
    std::uint16_t port = kDefaultExternalOutputPort;
    /// 送り出すバスの entity_id（Master か、適用中のルーティングのバス）。
    std::string source_id = "master";
    ExternalOutputProfile profile = ExternalOutputProfile::kOpusStereo;
    /// RTP のペイロードタイプ（動的な範囲の 96〜127）。受信機の SDP と合わせる。
    std::uint8_t payload_type = kDefaultExternalOutputPayloadType;
    SrtpSuite crypto_suite = SrtpSuite::kAesCm128HmacSha1_80;

    friend bool operator==(const ExternalOutputConfig&, const ExternalOutputConfig&) = default;
};

/// SRTP 外部出力の状態。entity_id は "external_output"。
/// revision は設定、鍵の有無、送信の開始と停止のコマンドで進む。接続テストの終了のような
/// エンジンが観測して変わるだけの値では進まない。
struct ExternalOutput {
    std::string entity_id;
    Revision revision = 0;
    ExternalOutputConfig config;
    /// 鍵が設定済みなら true。鍵そのものは UI に返さない。
    bool key_configured = false;
    /// 初期ミュートの要件により既定値は STOPPED。
    ExternalOutputState state = ExternalOutputState::kStopped;
    /// 直前の開始か接続テストの結果。まだなければ std::nullopt。
    std::optional<ExternalOutputResult> last_result;

    friend bool operator==(const ExternalOutput&, const ExternalOutput&) = default;
};

/// 挿入に使えるプラグイン 1 つ（プラグインの一覧の 1 項目）。
struct PluginEntry {
    /// 挿入の plugin_id に使う識別子。
    std::string plugin_id;
    std::string name;     ///< 表示名
    std::string vendor;   ///< 製造元
    std::string version;  ///< プラグインのバージョン（表示用）
    /// 音声入力を持たない VSTi なら true。VSTi は挿入にできない（UNSUPPORTED_PLUGIN）。
    bool is_instrument = false;

    friend bool operator==(const PluginEntry&, const PluginEntry&) = default;
};

/// スキャンで読み込み不可にしたプラグインファイル。
struct BlockedPluginFile {
    /// ファイルのパス。長すぎればファイル名だけにする。
    std::string path;
    BlockedPluginReason reason = BlockedPluginReason::kCrashed;

    friend bool operator==(const BlockedPluginFile&, const BlockedPluginFile&) = default;
};

/// 挿入 1 つの読み込みの状態。entity_id は適用中のルーティングの挿入のもの。
struct PluginInsertStatus {
    std::string entity_id;
    PluginInsertState state = PluginInsertState::kLoading;
    /// state が FAILED のときの理由。それ以外は std::nullopt。
    std::optional<PluginInsertFailure> failure;
    /// 挿入のプラグインが信頼済み（インプロセスで動かす）なら true。false ならアウトオブプロセス
    /// （docs/adr/0063-plugin-out-of-process.md）。
    bool trusted = false;

    friend bool operator==(const PluginInsertStatus&, const PluginInsertStatus&) = default;
};

/// プラグインのスキャンと挿入の状態。entity_id は "plugins"（docs/adr/0042-plugin-insert.md）。
/// スナップショットとは別のメッセージ（plugins_updated）で、スナップショットの直後と変化のたびに
/// 送る。スナップショットは 1 メッセージの上限の近くまで使うため。
/// revision はどのコマンドでも進まない（スキャンの状態と挿入の状態は観測値）。
struct PluginsInfo {
    std::string entity_id;
    Revision revision = 0;
    /// スキャン中なら true。
    bool scanning = false;
    /// プラグインの一覧の世代。一覧が変わるたびに進む。UI は同じ世代のページ
    /// （plugin_catalog_page）を catalog_size 件そろえて一覧にする。
    std::uint64_t catalog_generation = 0;
    /// プラグインの一覧の件数。
    std::uint64_t catalog_size = 0;
    /// 読み込み不可のファイル（kMaxBlockedPluginFiles 件まで）。
    std::vector<BlockedPluginFile> blocked;
    /// 適用中のルーティングの挿入と音源の状態。挿入の並び、音源の並びの順。
    std::vector<PluginInsertStatus> inserts;

    friend bool operator==(const PluginsInfo&, const PluginsInfo&) = default;
};

/// 録音の設定（docs/adr/0043-recording-and-media-player.md）。
struct RecorderConfig {
    RecordingFormat format = RecordingFormat::kWav;
    /// メディアフォルダ（録音の保存先で、プレイヤーのライブラリの場所）。エンジンが既定値を入れる。
    std::string folder;
    /// 録る対象（ストリップ、"master"、バスの entity_id）。この順に番号を振ってファイルにする。
    std::vector<std::string> sources;

    friend bool operator==(const RecorderConfig&, const RecorderConfig&) = default;
};

/// 録音中か直前の録音のトラック 1 本。
struct RecordingTrackInfo {
    /// 録る対象の entity_id。
    std::string source_id;
    /// ファイル名（テイクのフォルダの中）。
    std::string file_name;
    /// ディスクの書き込みが間に合わず、無音で埋めた長さ（ms）。
    std::uint64_t dropped_ms = 0;

    friend bool operator==(const RecordingTrackInfo&, const RecordingTrackInfo&) = default;
};

/// 録音の状態。entity_id は "recorder"。
/// revision は設定の変更、録音の開始と停止（失敗による停止を含む）で進む。経過時間と欠落は
/// 観測値なので進まない。
struct Recorder {
    std::string entity_id;
    Revision revision = 0;
    RecorderConfig config;
    RecorderState state = RecorderState::kStopped;
    /// 録音中か直前の録音のテイク（メディアフォルダの中のフォルダ名）。まだなければ std::nullopt。
    std::optional<std::string> take;
    /// 録音中か直前の録音の経過時間（ms）。
    std::uint64_t elapsed_ms = 0;
    /// 録音中か直前の録音のトラック。
    std::vector<RecordingTrackInfo> tracks;
    /// 直前の開始か録音の結果。まだなければ std::nullopt。
    std::optional<RecorderResult> last_result;

    friend bool operator==(const Recorder&, const Recorder&) = default;
};

/// メディアのライブラリのファイル 1 つ。
struct MediaFile {
    /// メディアフォルダからの相対パス（区切りは "/"）。
    std::string path;

    friend bool operator==(const MediaFile&, const MediaFile&) = default;
};

/// メディアプレイヤーの状態。entity_id は "media_player"。
/// revision はファイルの読み込み、再生の操作、シーク、流す先の変更で進む。再生位置と、ファイルの
/// 終わりでの停止は観測値なので進まない。
struct MediaPlayer {
    std::string entity_id;
    Revision revision = 0;
    /// 読み込んだファイルのライブラリの相対パス。なければ std::nullopt。
    std::optional<std::string> file;
    /// 読み込んだファイルのチャンネル数（1 か 2）。ファイルがなければ 0。
    std::uint8_t channels = 0;
    /// 読み込んだファイルの長さ（ms）。
    std::uint64_t duration_ms = 0;
    /// 流す先（"master" かバスの entity_id）。
    std::string target = "master";
    MediaTransport transport = MediaTransport::kStopped;
    /// 再生位置（ms）。
    std::uint64_t position_ms = 0;
    /// 直前の読み込みか再生の結果。まだなければ std::nullopt。
    std::optional<MediaResult> last_result;

    friend bool operator==(const MediaPlayer&, const MediaPlayer&) = default;
};

/// 親機モードの全状態。UI の接続時にエンジンが送る。
struct MixerSnapshot {
    SessionInfo session;
    /// エンジンが決めた並び順。
    std::vector<ChannelStrip> channels;
    MasterStrip master;
    std::vector<PendingParticipant> pending;
    RoutingInfo routing;
    ExternalOutput external_output;
    Recorder recorder;
    MediaPlayer media_player;
    /// メディアのライブラリ（パスの昇順）。
    std::vector<MediaFile> media_library;

    friend bool operator==(const MixerSnapshot&, const MixerSnapshot&) = default;
};

/// 子機で選べる入力デバイス。
struct InputDevice {
    /// デバイス固有の永続 ID。
    std::string id;
    std::string name;

    friend bool operator==(const InputDevice&, const InputDevice&) = default;
};

/// 子機モードの全状態。entity は 1 つで、接続状態の遷移では revision を進めない。
struct ClientSnapshot {
    std::string entity_id;
    Revision revision = 0;
    ClientState client_state = ClientState::kDisconnected;
    /// FAILED の原因か、DISCONNECTED の直前の終了理由。
    std::optional<ErrorCode> failure_code;
    /// 接続先のセッション名。わかるまでは std::nullopt。
    std::optional<std::string> session_name;
    std::vector<InputDevice> input_devices;
    /// 選択中の入力デバイスの ID。std::nullopt は「入力なし」。
    std::optional<std::string> selected_input_id;
    /// 選択中のデバイスが抜去されて入力がない。
    bool input_missing = false;
    /// 送信ミュート。マイクを選んだだけでは送信しないよう、既定値は true。
    bool send_muted = true;
    /// 送信レベル（-60〜+12 dB）。
    double send_level_db = 0.0;
    /// 親機が返送モニターをミュート（OFF）にしている。子機からは解除できない。
    bool return_muted = true;
    /// マイク入力のチャンネル数（1 か 2）。ステレオはオーディオインターフェースのライン入力など。
    std::uint8_t input_channels = 1;
    /// アプリ音声（PC で再生している音）も送る。出演者が選んだときだけ送るので、既定値は false。
    bool app_audio = false;
    /// 返送を鳴らせる出力デバイス。接続時と、選択や抜去のときに列挙し直す。
    std::vector<OutputDevice> output_devices;
    /// 返送を鳴らす出力デバイスの ID。std::nullopt は「出力なし」（返送を鳴らさない）。
    /// 抜去されたときは抜けたデバイスの ID を残す（挿し直したデバイスを選び直しやすくするため）。
    std::optional<std::string> selected_output_id;
    /// 選択中の出力デバイスが抜去されて、返送を鳴らしていない。ほかのデバイスへは切り替えない。
    bool output_missing = false;
    /// 今つながっている MIDI 入力デバイス（kMaxMidiDevices 件まで）。子機が周期的に列挙し直す。
    std::vector<MidiDevice> midi_inputs;
    /// 親機へ送る MIDI 入力デバイスの ID。std::nullopt は「MIDI なし」。保存し、次の起動でも開く。
    /// 送るかどうかは send_muted に従う（docs/adr/0059-client-midi-send.md）。
    std::optional<std::string> selected_midi_input_id;
    /// 選択中の MIDI 入力デバイスが抜去されたか開けず、MIDI を送っていない。ほかのデバイスへは
    /// 切り替えず、同じデバイスが一覧に戻ったら開き直す。
    bool midi_input_missing = false;

    friend bool operator==(const ClientSnapshot&, const ClientSnapshot&) = default;
};

/// 更新の確認と適用の状態。entity_id は "update"。
/// pa-engine ではなく remote-pa が持つ。親機モードでは UI とエンジンの中継の途中で、子機モードでは
/// 子機ロジックの手前で、remote-pa が UI に送る（docs/adr/0013-installer-and-updater.md）。
/// revision は確認と適用の開始と、確認の結果の反映で進む。
struct UpdateInfo {
    std::string entity_id;
    Revision revision = 0;
    UpdateState state = UpdateState::kIdle;
    /// 適用できる新しい版のバージョン。なければ std::nullopt。
    std::optional<std::string> available_version;
    /// 直前の確認の結果。まだ確認していなければ std::nullopt。
    std::optional<UpdateCheckResult> last_check;

    friend bool operator==(const UpdateInfo&, const UpdateInfo&) = default;
};

/// 診断レポートの作成の状態。entity_id は "diagnostics"。親機モードと子機モードの両方で、
/// remote-pa が持つ（docs/adr/0061-diagnostic-report-from-ui.md）。
/// revision は作成を受け付けたときと、作り終えたときに進む。
struct DiagnosticsInfo {
    std::string entity_id;
    Revision revision = 0;
    DiagnosticsState state = DiagnosticsState::kIdle;

    friend bool operator==(const DiagnosticsInfo&, const DiagnosticsInfo&) = default;
};

}  // namespace vocroz::control_protocol
