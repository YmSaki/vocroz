// SPDX-License-Identifier: AGPL-3.0-only
//
// UI とエンジン間のメッセージの、どの entity にも共通する上限と範囲。
// 名前付きパイプ（ipc）と WebView のブリッジ（webui）のフレーミングも、同じ上限を使う。
#pragma once

#include <cstddef>
#include <cstdint>

namespace vocroz::control_protocol {

/// 1 メッセージの JSON の最大バイト数。
/// 最大のメッセージは親機のスナップショットで、ストリップ 64 本でも 20 KiB 程度に収まる。
/// 余裕を見て 64 KiB
/// とし、これを超える入力は不正として読まずに拒否する（巨大な入力でメモリを使わせないため）。
inline constexpr std::size_t kMaxMessageBytes = std::size_t{64} * 1024;

/// 招待コードか招待 URL の最大バイト数。URL の一般的な実用上限に合わせる。
/// remote-pa が 2 つ目の起動から受け取る招待も同じ上限で確かめるので、公開ヘッダーに置く
/// （docs/adr/0048-single-instance-forwarding.md）。
inline constexpr std::size_t kMaxInviteBytes = 2048;

/// ゲインの有限の最小値（dB）。ミキサーのフェーダーと子機の送信レベルの下限はどちらも -60 dB で、
/// それより下のフェーダーは -∞ dB（JSON では null）になる。
inline constexpr double kMinFiniteGainDb = -60.0;

/// ゲインの最大値（dB）。ミキサーのフェーダーは +10 dB、子機の送信レベルは +12 dB までで、
/// 大きいほうに合わせる。entity ごとの上限は session が判断する。
inline constexpr double kMaxGainDb = 12.0;

/// ルーティングの遅延（手動ディレイと遅延ノード）の最大値（ms）。遅延ノードの上限（2
/// 秒）に合わせる。 entity ごとの範囲は session が判断する。
inline constexpr double kMaxRoutingDelayMs = 2000.0;

/// 全体の目標レイテンシー（ジッターバッファの深さの上限、ms）の範囲。
/// 下限は低遅延プロファイルの既定の下限（10ms、docs/adr/0002-opus-low-delay.md）、
/// 上限はジッターバッファが受け付ける最大値（250ms）に合わせる。
inline constexpr double kMinLatencyTargetMs = 10.0;
inline constexpr double kMaxLatencyTargetMs = 250.0;

/// 1 台の子機が送れる入力（ストリーム）の数の上限。親機では 1 本ずつ別のストリップになる。
/// マイク 2 本とアプリ音声のような使い方に足り、子機の CPU（ストリームごとの Opus のエンコード）と
/// 回線（1 本あたり
/// 128〜192kbps）の負荷を抑えられる値にする（docs/adr/0035-client-input-expansion.md）。
inline constexpr std::size_t kMaxInputStreams = 4;

/// 1 つの入力のチャンネル数の上限（ステレオ）。
inline constexpr std::size_t kMaxInputChannels = 2;

/// SRTP 外部出力の RTP のペイロードタイプの範囲（RFC 3551 の動的な範囲）と既定値。
/// 既定の 111 は WebRTC など多くの実装が Opus に使う値で、受信機の SDP と合わせやすい
/// （docs/adr/0040-srtp-external-output.md）。transport の kMinDynamicPayloadType と同じ値にする。
inline constexpr std::uint8_t kMinExternalOutputPayloadType = 96;
inline constexpr std::uint8_t kMaxExternalOutputPayloadType = 127;
inline constexpr std::uint8_t kDefaultExternalOutputPayloadType = 111;

/// SRTP 外部出力の宛先のポートの既定値。RTP/AVP の慣例的なポート（RFC 3551）。
inline constexpr std::uint16_t kDefaultExternalOutputPort = 5004;

/// SRTP 外部出力の宛先のホスト名の最大バイト数（DNS の名前の上限）。
inline constexpr std::size_t kMaxExternalOutputHostBytes = 253;

/// SRTP 外部出力の鍵の文字列の最大バイト数。30 バイトの Base64（40 文字）に "inline:" を付けた
/// 長さに、前後の空白の余裕を足す。形式の検証は session が行う。
inline constexpr std::size_t kMaxSrtpKeyBytes = 64;

/// 映像の外部出力（SRT）の宛先のポートの既定値。配信ソフト（OBS など）の SRT の例でよく使われる
/// ポート。受信側の待ち受けと合わせる（docs/adr/0046-video-architecture.md）。
inline constexpr std::uint16_t kDefaultVideoOutputPort = 9000;
/// 映像の外部出力の宛先のホスト名の最大バイト数（DNS の名前の上限）。
inline constexpr std::size_t kMaxVideoOutputHostBytes = 253;
/// 映像の外部出力の SRT の latency の範囲と既定（ms）。video の StreamTarget と同じ値にする
/// （session が同じことを確かめる）。
inline constexpr std::uint32_t kMinVideoOutputLatencyMs = 20;
inline constexpr std::uint32_t kMaxVideoOutputLatencyMs = 8000;
inline constexpr std::uint32_t kDefaultVideoOutputLatencyMs = 120;
/// 映像の外部出力の SRT の stream ID の最大バイト数（libsrt の上限）。
inline constexpr std::size_t kMaxVideoOutputStreamIdBytes = 512;
/// 映像の外部出力の SRT の passphrase の長さ（バイト。SRT の仕様の 10〜79 文字）。
inline constexpr std::size_t kMinVideoOutputPassphraseBytes = 10;
inline constexpr std::size_t kMaxVideoOutputPassphraseBytes = 79;

/// プラグインの識別子の上限（バイト）。JUCE の識別子は「形式-名前-ファイルのハッシュ-ID」で、
/// 名前の長さで変わる（多くは 60 バイト前後）。長い製品名でも収まり、挿入の上限（32）まで並べても
/// スナップショットが kMaxMessageBytes
/// に収まる値にする。この長さを超えるプラグインは一覧に載せない。
inline constexpr std::size_t kMaxPluginIdBytes = 256;

/// 参加者名、セッション名、デバイス名、短い識別 ID、バージョン、プラグインの名前とファイルの
/// パスなど、表示用の文字列の最大バイト数。
inline constexpr std::size_t kMaxTextBytes = 512;

/// プラグインの一覧のページ（plugin_catalog_page）1 つに載せる項目の上限。
/// 1 項目は識別子（256 バイト）と名前、製造元、バージョン（512 バイトずつ）で最大 2 KiB
/// 程度なので、 すべての項目が上限の長さでも kMaxMessageBytes
/// に収まる数にする。プラグインの一覧は数百件に
/// なるので、スナップショットには入れず、ページに分けて送る（docs/adr/0042-plugin-insert.md）。
inline constexpr std::size_t kMaxPluginCatalogPageEntries = 24;

/// プラグインの状態（plugins）に載せる、読み込み不可のファイルの上限。パスは kMaxTextBytes まで
/// なので、挿入の状態（32 件）と合わせても 1 メッセージに収まる数にする。
inline constexpr std::size_t kMaxBlockedPluginFiles = 32;

/// セッションの状態（SessionInfo）に載せる MIDI 入力デバイスの上限。会場で同時につなぐ MIDI 機器の
/// 数としては十分で、スナップショットの大きさを数 KiB に抑える数
/// （docs/adr/0056-instrument-and-midi-routing.md）。
inline constexpr std::size_t kMaxMidiDevices = 16;

/// MIDI 入力ポートの永続 ID の上限（バイト）。Windows のポートの ID はデバイスのパス
/// （"\\?\usb#vid_..." の形で 100 バイト前後）で、余裕を見る。MIDI の経路にも入り、適用中と
/// ステージング中の構成の両方に載るので、入力デバイスの ID（512 バイト）より短く抑える。
/// この長さを超えるポートは一覧に載せない（docs/adr/0056-instrument-and-midi-routing.md）。
inline constexpr std::size_t kMaxMidiDeviceIdBytes = 256;

/// 録音で同時に録れるトラックの数の上限。ストリップ 24 本とバス、Master をまとめて録れる数で、
/// ディスク I/O スレッドの書き出し（FLAC のエンコードを含む）が 1 周期に収まる数にする
/// （docs/adr/0043-recording-and-media-player.md）。
inline constexpr std::size_t kMaxRecordingTracks = 32;

/// メディアフォルダのパスの最大バイト数。Windows の長いパスの実用上限に余裕を持たせる。
inline constexpr std::size_t kMaxMediaFolderBytes = 1024;

/// メディアのライブラリのファイルの相対パスの最大バイト数。テイクのフォルダ（15 文字）と
/// ファイル名（番号、表示名 80 バイト、拡張子）が収まる長さ。
inline constexpr std::size_t kMaxMediaPathBytes = 240;

/// メディアのライブラリに載せるファイルの数の上限。上限まで並べても、スナップショットが
/// kMaxMessageBytes に収まる数にする（docs/adr/0043-recording-and-media-player.md）。
inline constexpr std::size_t kMaxMediaFiles = 128;

/// 映像のレイヤーの位置と大きさ（キャンバスの相対値）として読む値の範囲。メッセージとして読める
/// 有限の値かだけを確かめる粗い範囲で、レイヤーの配置の規則（どこまではみ出せるか、どこまで
/// 拡大できるか）は video のドメインが判断する（docs/adr/0046-video-architecture.md）。
inline constexpr double kMaxVideoLayerCoordinate = 16.0;

/// revision とシーケンス番号の最大値。UI（JavaScript）の数値で正確に表せる最大の整数（2^53 - 1）。
inline constexpr std::uint64_t kMaxCounter = (std::uint64_t{1} << 53) - 1;

}  // namespace vocroz::control_protocol
