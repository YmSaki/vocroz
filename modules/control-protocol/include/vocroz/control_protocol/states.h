// SPDX-License-Identifier: AGPL-3.0-only
//
// UI とエンジン間でやり取りする状態とエラーコードの列挙。
// 状態は互いに独立した軸（セッション、接続、信号、出力デバイス、子機）に分け、1
// つの列挙に混ぜない。 JSON では仕様書の正規名（UPPER_SNAKE_CASE）の文字列で表す。UI
// は正規名を表示せず、表示用ラベルに変換する。
#pragma once

namespace vocroz::control_protocol {

/// 親機のセッション状態。
/// 遷移は IDLE → CREATING → READY ⇄ ACTIVE → ENDING → IDLE。CREATING、READY、ACTIVE からは ERROR
/// へ移り、 ERROR からは IDLE へ戻る。
enum class SessionState {
    kIdle,      ///< IDLE: セッションなし
    kCreating,  ///< CREATING: ランデブーへの登録と鍵の生成中
    kReady,     ///< READY: 作成済みで、参加者なし
    kActive,    ///< ACTIVE: 1 人以上が CONNECTED か RECONNECTING
    kEnding,    ///< ENDING: 終了処理中
    kError,     ///< ERROR: 致命的なエラー。原因は SessionInfo::error_code
};

/// 親機側から見た参加者の接続状態。
enum class ConnectionState {
    kPending,  ///< PENDING: 承認待ち。ストリップは持たず、承認パネルにだけ出る
    kConnecting,    ///< CONNECTING: 承認済みで、経路の確立と鍵交換の実行中
    kConnected,     ///< CONNECTED: 暗号化セッションと制御チャネルが確立済み
    kReconnecting,  ///< RECONNECTING: 受信が途絶え、再接続の猶予中
    kLost,    ///< LOST: 再接続の猶予切れ。ストリップは位置を保ったまま残る
    kFailed,  ///< FAILED: 経路を確立できなかった。原因は ChannelStrip::error_code
};

/// 信号状態。接続状態が CONNECTED のときだけ値を持つ。
enum class SignalState {
    kReceiving,  ///< RECEIVING: 有効な音声フレームを受信中（親機のチャンネルミュート中も含む）
    kPaused,     ///< PAUSED: 子機の送信ミュートで意図的に止まっている
    kResuming,  ///< RESUMING: 送信ミュートの解除後、最初のフレームを待っている
    kNoSignal,  ///< NO_SIGNAL: 送信中のはずのフレームが届かず、無音にしている
};

/// 親機の出力デバイスの状態。
enum class OutputDeviceState {
    kNone,  ///< NONE: 出力デバイスが未選択
    kOpen,  ///< OPEN: 選択したデバイスへ出力中
    kLost,  ///< LOST: 使用中のデバイスが消えた。Master は SAFETY
            ///< でミュートされ、他のデバイスへは切り替えない
};

/// Master をミュートした主体。
enum class MasterMuteReason {
    kOperator,  ///< OPERATOR: オペレーターの操作
    kSafety,    ///< SAFETY:
              ///< 出力デバイスの消失などでエンジンが安全のために設定した。解除はオペレーターだけができる
};

/// 子機の接続状態。
enum class ClientState {
    kDisconnected,  ///< DISCONNECTED: 未接続。直前の終了理由を ClientSnapshot::failure_code
                    ///< に持てる
    kResolving,        ///< RESOLVING: 招待コードをランデブーサーバーで解決中
    kAuthenticating,   ///< AUTHENTICATING: 参加要求の送信と認証
    kWaitingApproval,  ///< WAITING_APPROVAL: 親機の承認待ち
    kConnecting,       ///< CONNECTING: 承認後、経路の確立と鍵交換の実行中
    kConnected,        ///< CONNECTED: 接続済み
    kReconnecting,     ///< RECONNECTING: 受信が途絶え、再接続を試行中
    kFailed,           ///< FAILED: 終端的な失敗。自動では再試行しない
};

/// エンジンが返すエラーコード。UI はこのコードからローカライズ済みのメッセージを表示する。
/// 子機の FAILED と DISCONNECTED
/// の理由、セッションとストリップの失敗の原因、コマンドの拒否理由に共通で使う。
enum class ErrorCode {
    kRejected,          ///< REJECTED: 親機が参加を承認しなかった
    kInviteExpired,     ///< INVITE_EXPIRED: 招待の有効期限切れ
    kInviteRevoked,     ///< INVITE_REVOKED: 招待が取り消された
    kInviteInvalid,     ///< INVITE_INVALID: 招待コードか URL の形式が正しくない
    kUnreachable,       ///< UNREACHABLE: NAT 越えが成立しなかった
    kReconnectTimeout,  ///< RECONNECT_TIMEOUT: 再接続の猶予切れ
    kSessionEnded,      ///< SESSION_ENDED: 親機がセッションを終了した
    kRevisionConflict,  ///< REVISION_CONFLICT: コマンドの expected_revision が entity の revision
                        ///< と違う
    kNotFound,      ///< NOT_FOUND: コマンドの対象の entity がない
    kInvalidState,  ///< INVALID_STATE: 今の状態ではそのコマンドを適用できない
    kEngineError,   ///< ENGINE_ERROR: エンジン内部のエラー
    kDeviceUnavailable,  ///< DEVICE_UNAVAILABLE: 選んだデバイスがないか、開けない
    /// INVITE_UNVERIFIABLE: 招待に親機の鍵の指紋がない（招待コードだけか、指紋のない旧形式の
    /// URL）。 親機を確かめられないので参加しない（docs/adr/0054-invite-host-key-fingerprint.md）
    kInviteUnverifiable,
    /// HOST_KEY_MISMATCH: ランデブーサーバーが返した親機の公開鍵が、招待の指紋と一致しない。
    /// なりすましの疑いがあるので接続しない（docs/adr/0054-invite-host-key-fingerprint.md）
    kHostKeyMismatch,
};

/// エンジンからの通知の重要度。
enum class NoticeSeverity {
    kInfo,     ///< info: 4 秒で消えるトースト
    kWarning,  ///< warning: 8 秒表示する警告
};

/// ルーティングのバスの種類。処理は同じで、ルーティング画面での表示と既定の送り方だけが違う。
enum class BusKind {
    kUser,  ///< USER: ユーザーバス（サブグループ、エフェクトの送りなど）
    kCue,  ///< CUE: キューやモニターのバス（出演者への返しや、オペレーターのモニター）
};

/// センドを取り出す位置。
enum class SendTap {
    kPostFader,  ///< POST_FADER: 送り元のフェーダーとミュートの後
    /// PRE_FADER: 送り元のフェーダーとミュートの前（モニターの返しなど）。
    /// 送り元のミュートでは止まらないので、センドのミュートで止める。
    kPreFader,
};

/// ステージングしたルーティングを適用できない理由。最初に見つかった 1 つだけを返す。
enum class RoutingIssue {
    kInvalidId,  ///< INVALID_ID: entity_id が種類ごとの接頭辞（bus- など）で始まらない
    kDuplicateId,   ///< DUPLICATE_ID: 同じ entity_id が複数ある
    kTooManyItems,  ///< TOO_MANY_ITEMS: バス、出力、センド、遅延ノードのいずれかが上限を超える
    kUnknownNode,  ///< UNKNOWN_NODE: センドや手動ディレイが存在しないノードを指している
    kInvalidSend,  ///< INVALID_SEND:
                   ///< つなげない組み合わせ（ストリップへの入力、出力からの送りなど）か、重複
    kInvalidSendTap,  ///< INVALID_SEND_TAP: プリフェーダーの送り元がストリップでもバスでもない
    kDelayOutOfRange,  ///< DELAY_OUT_OF_RANGE: 手動ディレイか遅延ノードの遅延が範囲外
    kOutputChannelOutOfRange,  ///< OUTPUT_CHANNEL_OUT_OF_RANGE: 出力のチャンネルが範囲外
    kOverlappingOutputs,  ///< OVERLAPPING_OUTPUTS: 複数の出力が同じデバイスのチャンネルに書く
    kUndelayedLoop,  ///< UNDELAYED_LOOP: 遅延ノードを通らないループがある。承認しても適用できない
    kUnknownPlugin,  ///< UNKNOWN_PLUGIN: 挿入のプラグインがプラグインの一覧にない
    /// UNSUPPORTED_PLUGIN: 挿入にできないプラグイン（音声入力を持たない VSTi）か、
    /// 音源にできないプラグイン（音声入力を持つエフェクト）
    kUnsupportedPlugin,
    /// INVALID_MIDI_ROUTE: MIDI の経路の送り先が音源でない、ソースのストリップがない、
    /// ソースのデバイスの ID が空、同じソースと音源の組が重複する、のいずれか
    /// （docs/adr/0056-instrument-and-midi-routing.md）
    kInvalidMidiRoute,
};

/// MIDI の経路のソースの種類（docs/adr/0056-instrument-and-midi-routing.md）。
enum class MidiSourceKind {
    kDevice,  ///< DEVICE: 親機につないだ MIDI デバイス（ポートの永続 ID で指す）
    kStrip,  ///< STRIP: 子機の MIDI（その子機のストリップの entity_id で指す）
};

/// 子機の入力の種類。ストリップの表示（マイク、アプリ音声）に使う。
enum class InputSourceKind {
    kMicrophone,  ///< MICROPHONE: 入力デバイス（マイク、ライン入力、オーディオインターフェース）
    kApplicationAudio,  ///< APP_AUDIO: PC 内のアプリ音声（WASAPI のループバック）
};

/// SRTP 外部出力の送信の状態（docs/adr/0040-srtp-external-output.md）。
/// 起動時と再起動時は必ず STOPPED から始める（初期ミュートの製品要件）。
enum class ExternalOutputState {
    kStopped,  ///< STOPPED: 送っていない
    kRunning,  ///< RUNNING: 送り出すバスの音を送信中
    kTesting,  ///< TESTING: 接続テストの試験音を送信中
};

/// SRTP 外部出力のコーデックのプロファイル。どちらも Opus の 5 ms フレーム。
enum class ExternalOutputProfile {
    kOpusStereo,  ///< OPUS_STEREO: Opus のステレオ
    kOpusMono,    ///< OPUS_MONO: Opus のモノラル（128 kbps）
};

/// SRTP の暗号スイート。名前は SDES（RFC 4568）の a=crypto 属性の表記に合わせる。
enum class SrtpSuite {
    kAesCm128HmacSha1_80,  ///< AES_CM_128_HMAC_SHA1_80: 既定。ほぼすべての受信機が対応する
    kAesCm128HmacSha1_32,  ///< AES_CM_128_HMAC_SHA1_32: 認証タグが 32 ビットの短い形
};

/// SRTP 外部出力の開始か接続テストの結果。
enum class ExternalOutputResult {
    kOk,  ///< OK: 送信できた（受信機に届いたかまでは確かめられない）
    kResolveFailed,  ///< RESOLVE_FAILED: 宛先のホスト名を解決できなかった
    kSendFailed,     ///< SEND_FAILED: ソケットを開けないか、送信に失敗した
};

/// スキャンで読み込み不可にしたプラグインファイルの理由（docs/adr/0041-plugin-editor-and-failure-notice.md）。
enum class BlockedPluginReason {
    kCrashed,        ///< CRASHED: スキャン中にヘルパーが異常終了した
    kTimedOut,       ///< TIMED_OUT: スキャンが制限時間内に終わらなかった
    kInvalidOutput,  ///< INVALID_OUTPUT: スキャンの結果を読めなかった
};

/// 挿入のプラグインの読み込みの状態（docs/adr/0042-plugin-insert.md）。
enum class PluginInsertState {
    kLoading,  ///< LOADING: 読み込み中。その挿入を通る経路は無音
    kReady,    ///< READY: 読み込みが済み、経路をつないでいる
    /// FAILED: 読み込みか処理に失敗した。読み込み直す（reload_plugin）か、挿入を外して挿し直す
    /// まで経路は無音のまま
    kFailed,
};

/// 挿入のプラグインが失敗した理由。
enum class PluginInsertFailure {
    kNotFound,           ///< NOT_FOUND: プラグインが見つからない
    kInstantiateFailed,  ///< INSTANTIATE_FAILED: インスタンスを作れなかった
    kUnsupportedLayout,  ///< UNSUPPORTED_LAYOUT: チャンネル構成が合わない
    kProcessingFailed,   ///< PROCESSING_FAILED: 処理中に失敗した（例外か NaN）
    /// HOST_LOST: アウトオブプロセスのホストが終わった（プラグインが落ちた）
    /// （docs/adr/0063-plugin-out-of-process.md）
    kHostLost,
    /// NOT_RESPONDING: アウトオブプロセスのホストが応答しない（プラグインが止まった）
    kNotResponding,
};

/// 録音で書き出すファイルの形式（docs/adr/0043-recording-and-media-player.md）。
enum class RecordingFormat {
    kWav,   ///< WAV: 48 kHz、24 bit の WAV（4 GiB を超えたら RF64）
    kFlac,  ///< FLAC: 48 kHz、24 bit の FLAC
};

/// 録音の状態。起動時は必ず STOPPED から始める。
enum class RecorderState {
    kStopped,    ///< STOPPED: 録音していない
    kRecording,  ///< RECORDING: 録音中
};

/// 録音の開始か、録音中の書き出しの結果。
enum class RecorderResult {
    kOk,        ///< OK: 録音できた
    kDiskFull,  ///< DISK_FULL: 保存先の空き容量が足りない
    kIoError,   ///< IO_ERROR: ファイルを作れないか、書き出しに失敗した
    /// FOLDER_UNAVAILABLE: メディアフォルダを作れないか、テイクのフォルダを作れない
    kFolderUnavailable,
};

/// メディアプレイヤーの再生の状態。起動時とファイルを読み込んだ直後は STOPPED。
enum class MediaTransport {
    kStopped,  ///< STOPPED: 止まっている（位置は先頭）
    kPlaying,  ///< PLAYING: 再生中
    kPaused,   ///< PAUSED: 一時停止中
};

/// メディアプレイヤーのファイルの読み込みの結果。
enum class MediaResult {
    kOk,                 ///< OK: 読み込めた
    kNotFound,           ///< NOT_FOUND: ファイルがなくなっていた
    kUnsupportedFormat,  ///< UNSUPPORTED_FORMAT: 読めない形式か、壊れたファイル
    kIoError,            ///< IO_ERROR: 読み込みに失敗した
};

/// 映像のソースの種類（docs/adr/0046-video-architecture.md）。
enum class VideoSourceKind {
    kStillImage,  ///< STILL_IMAGE: 静止画（メディアフォルダの中のファイル）
    kWindow,      ///< WINDOW: ウィンドウのキャプチャ
    kDisplay,     ///< DISPLAY: 画面（モニター）のキャプチャ
};

/// 映像のソースの取り込みの状態。観測値なので、変わっても revision は進まない。
enum class VideoSourceStatus {
    kPending,  ///< PENDING: 映像のプロセスがまだ対象を探していない
    kActive,   ///< ACTIVE: 対象を取り込んでいる
    /// LOST: 対象が失われた（ウィンドウが閉じたなど）。レイヤーは透明になり、選び直すまで戻らない。
    kLost,
    kUnsupported,  ///< UNSUPPORTED: この PC では取り込めない
};

/// 映像のプロセス（pa-video）の状態（docs/adr/0046-video-architecture.md）。
/// 起動時は STOPPED。映像のプロセスを必要とする最初のコマンドで起動する。
enum class VideoProcessState {
    kStopped,   ///< STOPPED: 起動していない
    kStarting,  ///< STARTING:
                ///< 起動して、接続を待っている（異常終了やハングの後の自動の再起動を含む）
    kRunning,   ///< RUNNING: 動いている
    /// FAILED: 自動の再起動の上限を超えたので止めた。オペレーターの操作でだけ起動し直す
    kFailed,
};

/// 番組の映像の録画の状態（docs/adr/0046-video-architecture.md）。起動時は必ず STOPPED から始める。
/// 音声の録音（RecorderState）とは別に開始と停止をする。
enum class VideoRecorderState {
    kStopped,    ///< STOPPED: 録画していない
    kRecording,  ///< RECORDING: 録画中
};

/// 録画の開始か、録画中の結果。失敗はどれも録画だけを止め、音声は止めない。
enum class VideoRecorderResult {
    kOk,           ///< OK: 録画できた（止めて、ファイルを閉じた）
    kDiskFull,     ///< DISK_FULL: 保存先の空き容量が下限を下回った
    kWriteFailed,  ///< WRITE_FAILED: ファイルを作れないか、書き出しに失敗した
    kWriteStalled,  ///< WRITE_STALLED: 書き出しが 4 秒分以上遅れた（ディスクが追いつかない）
    kEncoderUnavailable,  ///< ENCODER_UNAVAILABLE: H.264 か AAC のエンコーダーがこの PC にない
    kEncodeFailed,  ///< ENCODE_FAILED: エンコードに失敗した
    kDeviceLost,    ///< DEVICE_LOST: GPU のデバイスが失われた
    /// FOLDER_UNAVAILABLE: メディアフォルダかテイクのフォルダを作れない
    kFolderUnavailable,
    /// PROCESS_FAILED: 録画中に映像のプロセスが終了したか、応答しなくなった。ファイルは次に映像の
    /// プロセスが起動したときに、最後の完全な 1 秒までに復旧する
    kProcessFailed,
};

/// 映像の外部出力（SRT 上の MPEG-TS）の状態（docs/adr/0046-video-architecture.md）。
/// 起動時と映像のプロセスの再起動の後は必ず STOPPED から始める（初期ミュートと同じ考え方）。
enum class VideoOutputState {
    kStopped,     ///< STOPPED: 送っていない
    kConnecting,  ///< CONNECTING: 受信側への接続を待っている
    kRunning,     ///< RUNNING: 受信側に接続して送信中
    kTesting,  ///< TESTING: 接続テスト中（接続の確立までを確かめ、何も送らずに切る）
};

/// 映像の外部出力の SRT の AES の鍵長。受信側の設定と合わせる。
enum class VideoOutputKeyLength {
    kAes128,  ///< AES_128: 既定。ほぼすべての受信側が対応する
    kAes256,  ///< AES_256
};

/// 映像の外部出力の開始、送信中、接続テストの結果。失敗はどれも外部出力だけを止め、音声と録画は
/// 止めない。
enum class VideoOutputResult {
    kOk,             ///< OK: 接続できた（開始か接続テスト）
    kResolveFailed,  ///< RESOLVE_FAILED: 宛先のホスト名を解決できなかった
    kConnectFailed,  ///< CONNECT_FAILED: 受信側が応答しない（待ち受けていない、ファイアウォール）
    /// REJECTED: 受信側に断られた（passphrase か鍵長の不一致、受信側が暗号化していない、stream ID）
    kRejected,
    kConnectionLost,  ///< CONNECTION_LOST: 送信中に接続が切れた
    kEncoderUnavailable,  ///< ENCODER_UNAVAILABLE: H.264 か AAC のエンコーダーがこの PC にない
    kEncodeFailed,  ///< ENCODE_FAILED: エンコードに失敗した
    kDeviceLost,    ///< DEVICE_LOST: GPU のデバイスが失われた
    /// PROCESS_FAILED: 映像のプロセスが終了したか、応答しなくなった
    kProcessFailed,
};

/// 更新の確認と適用の状態（docs/adr/0013-installer-and-updater.md）。
/// 正本は pa-engine ではなく remote-pa が持つ（pa-updater を起動するのが remote-pa のため）。
enum class UpdateState {
    kIdle,      ///< IDLE: 確認も適用もしていない
    kChecking,  ///< CHECKING: pa-updater --check の終了を待っている
    kApplying,  ///< APPLYING: pa-updater --apply --restart を起動した。remote-pa はこの後終了する
};

/// 診断レポートの作成の状態（docs/adr/0061-diagnostic-report-from-ui.md）。
/// 正本は remote-pa が持つ（エンジンが止まったときにも作れるよう、親機モードでも pa-engine には
/// 持たせない）。
enum class DiagnosticsState {
    kIdle,      ///< IDLE: 作っていない
    kCreating,  ///< CREATING: 作成用のスレッドでレポートを書いている
};

/// 直前の更新の確認の結果。
enum class UpdateCheckResult {
    kUpToDate,  ///< UP_TO_DATE: 今の版が最新
    kAvailable,  ///< AVAILABLE: 新しい版をダウンロードして検証した。適用できる
    kRejected,  ///< REJECTED: 署名かハッシュの検証に失敗し、ダウンロードしたものを捨てた
    kFailed,    ///< FAILED: 通信の失敗などで確認できなかった
};

}  // namespace vocroz::control_protocol
