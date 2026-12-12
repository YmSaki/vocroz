// SPDX-License-Identifier: AGPL-3.0-only
//
// UI からエンジンへのメッセージ（コマンド）。1 操作に 1 コマンド（コマンドパターン）。
//
// 離散コマンド（ミュート、承認など）は request_id、entity_id、expected_revision を持ち、
// エンジンは適用したら Ack、拒否したら Reject を返す。重複した request_id は無視される。
// 連続値（フェーダー、送信レベル）は SetGain で送り、送り元の UI と entity ごとのシーケンス番号で
// 後勝ちにする。
// SetGain は revision を進めず、expected_revision による競合の検出の対象外とする。
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/video_entities.h"

namespace vocroz::control_protocol {

/// セッションを作る（親機）。対象はセッションの entity。
struct CreateSession {
    friend bool operator==(const CreateSession&, const CreateSession&) = default;
};

/// セッションを終了する（親機）。対象はセッションの entity。
struct EndSession {
    friend bool operator==(const EndSession&, const EndSession&) = default;
};

/// チャンネルミュートを切り替える（親機）。対象はチャンネルストリップ。
struct SetChannelMute {
    bool muted = true;
    friend bool operator==(const SetChannelMute&, const SetChannelMute&) = default;
};

/// Master のミュートを切り替える（親機）。対象は Master。
struct SetMasterMute {
    bool muted = true;
    friend bool operator==(const SetMasterMute&, const SetMasterMute&) = default;
};

/// 参加を承認する（親機）。対象は承認待ちの参加者。
struct ApproveParticipant {
    friend bool operator==(const ApproveParticipant&, const ApproveParticipant&) = default;
};

/// 参加を拒否する（親機）。対象は承認待ちの参加者。
struct RejectParticipant {
    friend bool operator==(const RejectParticipant&, const RejectParticipant&) = default;
};

/// LOST などのストリップを削除する（親機）。対象はチャンネルストリップ。
struct RemoveStrip {
    friend bool operator==(const RemoveStrip&, const RemoveStrip&) = default;
};

/// 現在の招待を失効させ、新しい招待に差し替える（親機）。対象はセッションの entity。
/// READY と ACTIVE のときだけ行え、それ以外は INVALID_STATE で拒否する。古い招待での参加の申請は
/// INVITE_REVOKED で拒否される。新しい招待 URL は登録が済んでから SessionUpdated で知らせ、
/// それまでの invite_url は null になる。参加済みの子機の接続には影響しない。
struct RevokeInvite {
    friend bool operator==(const RevokeInvite&, const RevokeInvite&) = default;
};

/// 招待で参加する（子機）。対象は子機の entity。
struct Join {
    /// 招待コードか招待 URL。形式の検証は session が行う。
    std::string invite;
    friend bool operator==(const Join&, const Join&) = default;
};

/// セッションから抜ける（子機）。対象は子機の entity。
struct Leave {
    friend bool operator==(const Leave&, const Leave&) = default;
};

/// 入力デバイスを選ぶ（子機）。選んでも送信ミュートは変わらない。対象は子機の entity。
struct SelectInput {
    /// デバイスの永続 ID。std::nullopt は「入力なし」。
    std::optional<std::string> device_id;
    friend bool operator==(const SelectInput&, const SelectInput&) = default;
};

/// MIDI 機器を選ぶ（子機）。選んでも送信ミュートは変わらない（MIDI もマイクと同じ送信ミュートに
/// 従う）。対象は子機の entity。開けなければ DEVICE_UNAVAILABLE で拒否し、ほかの機器へは
/// 切り替えない（docs/adr/0059-client-midi-send.md）。
struct SelectMidiInput {
    /// MIDI 入力ポートの永続 ID（MidiDevice::id）。std::nullopt は「MIDI なし」。
    std::optional<std::string> device_id;
    friend bool operator==(const SelectMidiInput&, const SelectMidiInput&) = default;
};

/// 送信ミュートを切り替える（子機）。対象は子機の entity。
/// マイク、アプリ音声、MIDI に共通で、ミュート中はどれも送らない。
struct SetSendMute {
    bool muted = true;
    friend bool operator==(const SetSendMute&, const SetSendMute&) = default;
};

/// マイク入力のチャンネル数を切り替える（子機）。対象は子機の entity。
/// 親機では別の入力として扱われ、ストリップが作り直される（docs/adr/0035-client-input-expansion.md）。
struct SetInputChannels {
    /// 1（モノラル）か 2（ステレオ）。範囲の検証はデコーダーが行う。
    std::uint8_t channels = 1;
    friend bool operator==(const SetInputChannels&, const SetInputChannels&) = default;
};

/// アプリ音声を送るかを切り替える（子機）。対象は子機の entity。
/// 送信ミュートはマイクと共通で、切り替えても変わらない。
struct SetAppAudio {
    bool enabled = false;
    friend bool operator==(const SetAppAudio&, const SetAppAudio&) = default;
};

/// 出力デバイスを選ぶ。
/// 親機では対象はセッションの entity で、Master を鳴らすデバイスを選ぶ。選んでも Master の
/// ミュートは変わらない（音を出すかはオペレーターが Master で決める）。
/// 子機では対象は子機の entity で、返送モニターを鳴らすデバイスを選ぶ。返送のミュートは親機が
/// 決めるので、選んでも変わらない（docs/adr/0036-return-monitor.md）。
/// どちらも、デバイスを開けなければ DEVICE_UNAVAILABLE で拒否し、ほかのデバイスへは切り替えない。
struct SelectOutput {
    /// デバイスの永続 ID。std::nullopt は「出力なし」（出力を止める）。
    std::optional<std::string> device_id;
    friend bool operator==(const SelectOutput&, const SelectOutput&) = default;
};

/// ルーティングの構成をステージングする（親機）。対象は "routing"。
/// エンジンは構成を検証して結果とともに保持するだけで、音声のグラフはまだ変えない。
/// 検証で問題が見つかってもステージングは受け付け、理由を RoutingCheck で知らせる。
struct StageRouting {
    RoutingConfig config;
    friend bool operator==(const StageRouting&, const StageRouting&) = default;
};

/// ステージング中の構成を適用する（親機）。対象は "routing"。
/// 遅延ノードを通るループがある構成は、approve_feedback が true のときだけ適用する。
struct CommitRouting {
    /// オペレーターがループを確認して承認した。
    bool approve_feedback = false;
    friend bool operator==(const CommitRouting&, const CommitRouting&) = default;
};

/// ステージング中の構成を捨てる（親機）。対象は "routing"。
struct DiscardRouting {
    friend bool operator==(const DiscardRouting&, const DiscardRouting&) = default;
};

/// バスかセンドのミュートを切り替える（親機）。対象はバスかセンド。
struct SetRouteMute {
    bool muted = true;
    friend bool operator==(const SetRouteMute&, const SetRouteMute&) = default;
};

/// 返送モニター（Minus-Me）のミュートを切り替える（親機）。対象はチャンネルストリップ。
/// ミュート中は、そのストリップの子機への返送の送信を止める（docs/adr/0036-return-monitor.md）。
struct SetReturnMute {
    bool muted = true;

    friend bool operator==(const SetReturnMute&, const SetReturnMute&) = default;
};

/// 全体の目標レイテンシーを変える（親機）。対象は "session"。
struct SetLatencyTarget {
    /// 目標（ms）。kMinLatencyTargetMs〜kMaxLatencyTargetMs。
    double target_ms = 20.0;
    friend bool operator==(const SetLatencyTarget&, const SetLatencyTarget&) = default;
};

/// SRTP 外部出力の設定を変える（親機）。対象は "external_output"。
/// 送信中と接続テスト中は INVALID_STATE で拒否する（設定は止めてから変える）。
/// 送り出すバスがなければ NOT_FOUND で拒否する。
struct SetExternalOutputConfig {
    ExternalOutputConfig config;
    friend bool operator==(const SetExternalOutputConfig&,
                           const SetExternalOutputConfig&) = default;
};

/// SRTP 外部出力の鍵を設定する（親機）。対象は "external_output"。
/// 形式は SDES（RFC 4568）の inline: の鍵（30 バイトの Base64）。形式が正しくなければ
/// INVALID_STATE で拒否する。送信中と接続テスト中も INVALID_STATE で拒否する。
/// 鍵はエンジンが DPAPI で保存し、スナップショットとイベントには設定済みかどうかだけを載せる。
struct SetExternalOutputKey {
    std::string key;
    friend bool operator==(const SetExternalOutputKey&, const SetExternalOutputKey&) = default;
};

/// SRTP 外部出力の送信を開始か停止する（親機）。対象は "external_output"。
/// 宛先か鍵が未設定なら、開始は INVALID_STATE で拒否する（平文では送らない）。
struct SetExternalOutputRunning {
    bool running = false;
    friend bool operator==(const SetExternalOutputRunning&,
                           const SetExternalOutputRunning&) = default;
};

/// SRTP 外部出力の接続テストを始める（親機）。対象は "external_output"。
/// 停止中だけ行える。同じ SRTP の経路で試験音を数秒送り、結果を ExternalOutput::last_result で
/// 知らせる。
struct TestExternalOutput {
    friend bool operator==(const TestExternalOutput&, const TestExternalOutput&) = default;
};

/// プラグインをスキャンし直す（親機）。対象は "plugins"。
/// スキャン中なら、今のスキャンが済んでからもう一度スキャンする。変更のないファイルは
/// スキャンしない（docs/adr/0032-plugin-catalog-and-loader.md）。
struct RescanPlugins {
    friend bool operator==(const RescanPlugins&, const RescanPlugins&) = default;
};

/// すべての MIDI の入力（MIDI デバイスと子機）に Panic を求める（親機）。対象は "plugins"。
/// すべての経路で、発音中のノートに Note Off を、踏まれたペダルにサステインのオフを送る。
/// "plugins" の revision は固定なので、表示が古くても REVISION_CONFLICT で拒否されない
/// （docs/adr/0056-instrument-and-midi-routing.md）。
struct MidiPanic {
    friend bool operator==(const MidiPanic&, const MidiPanic&) = default;
};

/// 挿入か音源のプラグインのエディターを開く（親機）。対象は "plugins"。
/// 開いていれば前面に出す。挿入がなければ NOT_FOUND、読み込みが済んでいなければ（読み込み中か
/// 失敗）INVALID_STATE で拒否する。ウィンドウを開けなかったことは、後で通知
/// （plugin_editor_failed）で知らせる（docs/adr/0041-plugin-editor-and-failure-notice.md）。
struct OpenPluginEditor {
    /// 適用中のルーティングの挿入の entity_id。
    std::string insert_id;
    friend bool operator==(const OpenPluginEditor&, const OpenPluginEditor&) = default;
};

/// 失敗した挿入か音源のプラグインを、挿し直さずに新しいインスタンスで読み込み直す（親機）。
/// 対象は "plugins"。挿入がなければ NOT_FOUND、失敗していなければ（読み込み中か使用中）
/// INVALID_STATE で拒否する。状態は、今のインスタンスから取れればそれを、取れなければ（ホストが
/// 落ちた）最後に保存した状態を戻す。読み込みが済むまで、その経路は無音のまま
/// （docs/adr/0063-plugin-out-of-process.md）。
struct ReloadPlugin {
    /// 適用中のルーティングの挿入か音源の entity_id。
    std::string insert_id;
    friend bool operator==(const ReloadPlugin&, const ReloadPlugin&) = default;
};

/// プラグインを信頼済み（インプロセスで動かす）にするか、やめる（アウトオブプロセスに戻す）
/// （親機）。対象は "plugins"。値を指定する操作なので、同じ値を何度送っても結果は同じ。
/// 変えたら、そのプラグインを使っている挿入と音源を、状態を取ってから新しい実行の場所で
/// 読み込み直す。読み込みが済むまで、その経路は無音になる。信頼済みのプラグインの数が上限に
/// 達していれば、信頼済みにする操作を INVALID_STATE で拒否する
/// （docs/adr/0063-plugin-out-of-process.md）。
struct SetPluginTrusted {
    /// プラグインの識別子（プラグインの一覧の plugin_id）。
    std::string plugin_id;
    /// 信頼済みにするなら true。
    bool trusted = false;
    friend bool operator==(const SetPluginTrusted&, const SetPluginTrusted&) = default;
};

/// 録音の設定を変える（親機）。対象は "recorder"。
/// 録音中は INVALID_STATE で拒否する。録る対象がストリップ、Master、バスのどれでもなければ
/// NOT_FOUND で拒否する（docs/adr/0043-recording-and-media-player.md）。
struct SetRecorderConfig {
    RecorderConfig config;
    friend bool operator==(const SetRecorderConfig&, const SetRecorderConfig&) = default;
};

/// 録音を開始か停止する（親機）。対象は "recorder"。
/// 録る対象がなければ、開始は INVALID_STATE で拒否する。ファイルを開けなかったときは
/// コマンドを受け付けたうえで STOPPED のまま Recorder::last_result で知らせる。
struct SetRecording {
    bool recording = false;
    friend bool operator==(const SetRecording&, const SetRecording&) = default;
};

/// メディアプレイヤーにファイルを読み込む（親機）。対象は "media_player"。
/// path はライブラリの相対パス。空ならファイルを外す。ライブラリにないパスは NOT_FOUND で拒否する。
/// 開けなかったときはコマンドを受け付けたうえで、ファイルなしのまま MediaPlayer::last_result
/// で知らせる。
struct LoadMedia {
    std::string path;
    friend bool operator==(const LoadMedia&, const LoadMedia&) = default;
};

/// メディアプレイヤーを再生、一時停止、停止する（親機）。対象は "media_player"。
/// ファイルがなければ INVALID_STATE で拒否する。停止は一時停止と先頭へのシーク。
struct SetMediaTransport {
    MediaTransport transport = MediaTransport::kStopped;
    friend bool operator==(const SetMediaTransport&, const SetMediaTransport&) = default;
};

/// メディアプレイヤーの再生位置を移す（親機）。対象は "media_player"。
/// ファイルがなければ INVALID_STATE で拒否する。長さを超える位置は終わりとして扱う。
struct SeekMedia {
    std::uint64_t position_ms = 0;
    friend bool operator==(const SeekMedia&, const SeekMedia&) = default;
};

/// メディアプレイヤーの流す先を変える（親機）。対象は "media_player"。
/// Master か適用中のルーティングのバスでなければ NOT_FOUND で拒否する。
struct SetMediaTarget {
    std::string target;
    friend bool operator==(const SetMediaTarget&, const SetMediaTarget&) = default;
};

/// メディアのライブラリを作り直す（親機）。対象は "media_player"。
struct RefreshMediaLibrary {
    friend bool operator==(const RefreshMediaLibrary&, const RefreshMediaLibrary&) = default;
};

/// 映像のソースを足す（親機）。対象は "video"。ソースは PENDING から始まり、映像のプロセスが
/// 対象を探す（docs/adr/0046-video-architecture.md）。ID が使われている、規則に合わない、上限を
/// 超える、のどれかなら INVALID_STATE で拒否する。
struct AddVideoSource {
    /// UI が振る ID（"src-" で始まる）。
    std::string source_id;
    VideoSourceConfig config;
    friend bool operator==(const AddVideoSource&, const AddVideoSource&) = default;
};

/// 映像のソースの名前と対象を置き換える（親機）。対象はソース。対象を選び直したら PENDING に戻り、
/// LOST から抜けられる。規則に合わなければ INVALID_STATE で拒否する。
struct SetVideoSource {
    VideoSourceConfig config;
    friend bool operator==(const SetVideoSource&, const SetVideoSource&) = default;
};

/// 映像のソースを削除する（親機）。対象はソース。そのソースを描くレイヤーはすべてのシーンから
/// 取り除く。
struct RemoveVideoSource {
    friend bool operator==(const RemoveVideoSource&, const RemoveVideoSource&) = default;
};

/// シーンを足す（親機）。対象は "video"。足しただけでは番組に出ない。
struct AddVideoScene {
    /// UI が振る ID（"scene-" で始まる）。
    std::string scene_id;
    VideoSceneConfig config;
    friend bool operator==(const AddVideoScene&, const AddVideoScene&) = default;
};

/// シーンの名前とレイヤー（追加、削除、Z-order、配置）を丸ごと置き換える（親機）。対象はシーン。
/// 番組に出ていないシーンの編集がステージングにあたり、番組に出ているシーンの編集はそのまま番組に
/// 出る。規則に合わなければ INVALID_STATE で拒否する。
struct SetVideoScene {
    VideoSceneConfig config;
    friend bool operator==(const SetVideoScene&, const SetVideoScene&) = default;
};

/// シーンを削除する（親機）。対象はシーン。番組に出ているシーンは INVALID_STATE で拒否する
/// （先に別のシーンへ切り替える）。
struct RemoveVideoScene {
    friend bool operator==(const RemoveVideoScene&, const RemoveVideoScene&) = default;
};

/// 番組に出すシーンを切り替える（親機）。対象は "video"。ルーティングの適用にあたる操作で、
/// 編集の済んだシーンを一度に番組へ出す。シーンがなければ NOT_FOUND で拒否する。
struct SetProgramScene {
    /// シーンの ID。null は黒い画面。
    std::optional<std::string> scene_id;
    friend bool operator==(const SetProgramScene&, const SetProgramScene&) = default;
};

/// 合成の大きさとフレームレートを変える（親機）。対象は "video"。選べない組み合わせは
/// INVALID_STATE で拒否する。
struct SetVideoCanvas {
    VideoCanvas canvas;
    friend bool operator==(const SetVideoCanvas&, const SetVideoCanvas&) = default;
};

/// 番組の映像のプレビューを購読するか、やめる（親機）。対象は "video"。購読している間、エンジンは
/// プレビューの縮小画像（VideoPreview）を最大 10 fps で送る。Production Editor の窓が開いたら
/// 購読し、閉じたらやめる（docs/adr/0046-video-architecture.md）。購読は状態ではないので revision
/// は 進めず、Ack は今の revision を返す。購読したら、映像のプロセスが止まっていれば起動する。
struct SetVideoPreview {
    bool enabled = false;
    friend bool operator==(const SetVideoPreview&, const SetVideoPreview&) = default;
};

/// 自動の再起動の上限を超えて止めた（FAILED
/// の）映像のプロセスを、回数を数え直して起動し直す（親機）。 対象は
/// "video"。止まっているときも起動する。動いているか起動中なら何もしない。オペレーターが
/// 原因を確かめてから Production Editor
/// で押す操作で、映像のプロセスの状態は保存する状態ではないので revision は進めず、Ack は今の
/// revision を返す（docs/adr/0046-video-architecture.md）。
struct RestartVideoProcess {
    friend bool operator==(const RestartVideoProcess&, const RestartVideoProcess&) = default;
};

/// 番組の映像の録画を開始か停止する（親機）。対象は "video_recorder"。今と同じ状態を求めたら何も
/// せず、今の revision を返す。開始はメディアフォルダの下にテイクのフォルダを作り、映像のプロセスに
/// 録画を求める（止まっていれば起動する）。フォルダを作れなければ、コマンドを受け付けたうえで
/// STOPPED のまま VideoRecorder::last_result で知らせる。録画中の失敗も同じく last_result と
/// 通知（notice）で知らせる（docs/adr/0046-video-architecture.md）。
struct SetVideoRecording {
    bool recording = false;
    friend bool operator==(const SetVideoRecording&, const SetVideoRecording&) = default;
};

/// 映像の外部出力の設定を変える（親機）。対象は "video_output"。止めている間だけ変えられ、
/// 接続中、送信中、接続テスト中は INVALID_STATE で拒否する。ホスト名か stream ID に制御文字が
/// あれば INVALID_STATE
/// で拒否する。設定はエンジンが保存する（docs/adr/0046-video-architecture.md）。
struct SetVideoOutputConfig {
    VideoOutputConfig config;
    friend bool operator==(const SetVideoOutputConfig&, const SetVideoOutputConfig&) = default;
};

/// 映像の外部出力の SRT の passphrase を設定する（親機）。対象は "video_output"。
/// 長さは kMinVideoOutputPassphraseBytes〜kMaxVideoOutputPassphraseBytes で、制御文字があれば
/// INVALID_STATE で拒否する。止めている間だけ変えられる。passphrase はエンジンが DPAPI で保存し、
/// スナップショットとイベントには設定済みかどうかだけを載せる。ログにも出さない。
struct SetVideoOutputPassphrase {
    std::string passphrase;
    friend bool operator==(const SetVideoOutputPassphrase&,
                           const SetVideoOutputPassphrase&) = default;
};

/// 映像の外部出力を開始か停止する（親機）。対象は "video_output"。今と同じ状態を求めたら何もせず、
/// 今の revision を返す。宛先か passphrase が未設定なら、開始は INVALID_STATE で拒否する（平文では
/// 送らない）。接続テスト中の開始も INVALID_STATE。開始は映像のプロセスを起動し（止まっていれば）、
/// CONNECTING にして接続を求める。接続の結果は VideoOutput の state と last_result
/// と通知で知らせる。
struct SetVideoOutputRunning {
    bool running = false;
    friend bool operator==(const SetVideoOutputRunning&, const SetVideoOutputRunning&) = default;
};

/// 映像の外部出力の接続テストを始める（親機）。対象は "video_output"。止めている間だけ行え、
/// 宛先か passphrase が未設定なら INVALID_STATE で拒否する。SRT の接続の確立までを確かめて何も
/// 送らずに切り、結果を VideoOutput::last_result と通知で知らせる。
struct TestVideoOutput {
    friend bool operator==(const TestVideoOutput&, const TestVideoOutput&) = default;
};

/// 更新を今すぐ確認する。対象は "update"。親機モードと子機モードの両方で使える。
/// remote-pa が受け取り、pa-engine と子機ロジックには渡さない。確認中か適用中なら INVALID_STATE
/// で拒否する。結果は UpdateUpdated
/// と通知（notice）で知らせる（docs/adr/0013-installer-and-updater.md）。
struct CheckUpdate {
    friend bool operator==(const CheckUpdate&, const CheckUpdate&) = default;
};

/// 確認済みの更新を適用し、VOCROZ を再起動する。対象は "update"。
/// セッションの稼働中（親機はセッションが IDLE でないとき、子機は接続中）、確認中、適用中、
/// 適用できる更新がないときは INVALID_STATE で拒否する。pa-updater を起動できなければ
/// ENGINE_ERROR で拒否する。受け付けたら remote-pa は終了し、pa-updater が適用して起動し直す。
struct ApplyUpdate {
    friend bool operator==(const ApplyUpdate&, const ApplyUpdate&) = default;
};

/// 診断レポートを作り、置いた場所をエクスプローラーで開く。対象は "diagnostics"。
/// 親機モードと子機モードの両方で使える。remote-pa が受け取り、pa-engine と子機ロジックには
/// 渡さない。作成中なら INVALID_STATE で拒否する。受け付けたら Ack を返し、作成用のスレッドで
/// 作る。結果は DiagnosticsUpdated と通知（notice）で知らせる
/// （docs/adr/0061-diagnostic-report-from-ui.md）。
struct CreateDiagnosticReport {
    friend bool operator==(const CreateDiagnosticReport&, const CreateDiagnosticReport&) = default;
};

/// 離散コマンドの種類ごとの本体。
using DiscreteCommandBody = std::variant<
    CreateSession, EndSession, SetChannelMute, SetMasterMute, ApproveParticipant, RejectParticipant,
    RemoveStrip, Join, Leave, SelectInput, SetSendMute, StageRouting, CommitRouting, DiscardRouting,
    SetRouteMute, SelectOutput, SetReturnMute, SetInputChannels, SetAppAudio, SetLatencyTarget,
    SetExternalOutputConfig, SetExternalOutputKey, SetExternalOutputRunning, TestExternalOutput,
    RescanPlugins, OpenPluginEditor, MidiPanic, SetRecorderConfig, SetRecording, LoadMedia,
    SetMediaTransport, SeekMedia, SetMediaTarget, RefreshMediaLibrary, RevokeInvite, AddVideoSource,
    SetVideoSource, RemoveVideoSource, AddVideoScene, SetVideoScene, RemoveVideoScene,
    SetProgramScene, SetVideoCanvas, SetVideoPreview, RestartVideoProcess, SetVideoRecording,
    CheckUpdate, ApplyUpdate, SetVideoOutputConfig, SetVideoOutputPassphrase, SetVideoOutputRunning,
    TestVideoOutput, SelectMidiInput, CreateDiagnosticReport, ReloadPlugin, SetPluginTrusted>;

/// 離散コマンド。
struct DiscreteCommand {
    /// UI が振る要求の ID。Ack と Reject で同じ値が返る。
    std::string request_id;
    /// 操作の対象の entity。
    std::string entity_id;
    /// UI が表示している entity の revision。エンジンの revision と違えば REVISION_CONFLICT
    /// で拒否される。
    Revision expected_revision = 0;
    DiscreteCommandBody body;

    friend bool operator==(const DiscreteCommand&, const DiscreteCommand&) = default;
};

/// 連続値のコマンド（フェーダー、送信レベル、バスとセンドのレベル）。UI はドラッグ中に最大 60 Hz
/// で送る。 エンジンは受け取るたびに 5〜20 ms のゲインランプで適用し、GainAck を返す。
struct SetGain {
    std::string entity_id;
    /// 送り元の UI の entity ごとのシーケンス番号。エンジンは、同じ送り元から届いた適用済みより
    /// 小さい番号を捨てる。
    Sequence seq = 0;
    GainDb gain_db;
    /// 送り元の UI のインスタンスの ID。UI は画面を作るたびに新しい値を振り、seq を 1
    /// から数え直す。 開き直した画面の seq を、前の画面の seq と比べて捨てないため
    /// （docs/adr/0044-ui-instance-namespace.md）。
    std::string origin;

    friend bool operator==(const SetGain&, const SetGain&) = default;
};

/// レイヤーの配置のドラッグ（親機）。SetGain と同じく、送り元の UI と entity ごとのシーケンス番号で
/// 後勝ちにし、revision を進めない（ドラッグ中にシーンの離散の編集を REVISION_CONFLICT で弾かない
/// ため。docs/adr/0046-video-architecture.md）。エンジンは VideoLayerGeometryAck を返す。
/// レイヤーがないか、配置が規則に合わなければ何も返さずに捨てる。
struct SetVideoLayerGeometry {
    /// レイヤーの ID（"layer-" で始まる）。
    std::string entity_id;
    /// 送り元の UI の entity ごとのシーケンス番号。
    Sequence seq = 0;
    VideoLayerGeometry geometry;
    /// 送り元の UI のインスタンスの ID（SetGain の origin と同じ）。
    std::string origin;

    friend bool operator==(const SetVideoLayerGeometry&, const SetVideoLayerGeometry&) = default;
};

/// UI が接続したことを知らせる。エンジンはそのモードのスナップショットを返す。
struct Hello {
    friend bool operator==(const Hello&, const Hello&) = default;
};

/// UI からエンジンへのメッセージ。
using UiToEngineMessage = std::variant<Hello, DiscreteCommand, SetGain, SetVideoLayerGeometry>;

}  // namespace vocroz::control_protocol
