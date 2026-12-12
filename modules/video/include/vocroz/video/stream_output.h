// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の外部出力（SRT 上の MPEG-TS）の宛先と結果の値（docs/adr/0046-video-architecture.md の
// 「外部出力」）。宛先は pa-engine が保存した設定と passphrase から作って pa-video へ送り、
// 結果は pa-video が pa-engine へ知らせ、session が UI へ伝える。
// 値の規則（ホスト名、ポート、latency、passphrase の長さ、stream ID）は、UI から受けたとき
// （session）と、パイプから受けたとき（link_message_codec）の両方でここの関数で確かめる。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace vocroz::video {

/// SRT の AES の鍵長。passphrase から導く鍵の長さ。
enum class StreamKeyLength {
    kAes128,  ///< 128 ビット（既定。ほぼすべての受信側が対応する）
    kAes256,  ///< 256 ビット
};

/// ホスト名の上限（バイト）。DNS の名前の上限と同じ。
inline constexpr std::size_t kMaxStreamHostBytes = 253;
/// SRT の latency の範囲（ms）。下限は libsrt が受け付ける実用の値、上限は配信で使われる大きめの
/// 値（受信側の再送の待ちが長すぎると、音声の確認が遅れて運用できない）。
inline constexpr std::uint32_t kMinStreamLatencyMs = 20;
inline constexpr std::uint32_t kMaxStreamLatencyMs = 8000;
/// SRT の latency の既定（libsrt の既定と同じ 120 ms）。
inline constexpr std::uint32_t kDefaultStreamLatencyMs = 120;
/// passphrase の長さ（バイト）。SRT の仕様の範囲（10〜79 文字）。
inline constexpr std::size_t kMinStreamPassphraseBytes = 10;
inline constexpr std::size_t kMaxStreamPassphraseBytes = 79;
/// stream ID の上限（バイト）。SRT の SRTO_STREAMID の上限と同じ。
inline constexpr std::size_t kMaxStreamIdBytes = 512;

/// 外部出力の宛先（SRT の caller として接続する先）。passphrase は秘密情報で、ログに出さない。
struct StreamTarget {
    /// 受信側のホスト名か IP アドレス（UTF-8）。
    std::string host;
    /// 受信側の UDP ポート（1〜65535）。
    std::uint16_t port = 0;
    /// SRT の latency（ms）。
    std::uint32_t latency_ms = kDefaultStreamLatencyMs;
    StreamKeyLength key_length = StreamKeyLength::kAes128;
    /// SRT の stream ID。空なら送らない。受信側（配信ソフト）が配信の区別に使う。
    std::string stream_id;
    /// SRT の AES の passphrase。必須（平文の送信の経路を持たない）。
    std::string passphrase;

    friend bool operator==(const StreamTarget&, const StreamTarget&) = default;
};

/// 宛先として受け付けられるか（ホスト名が空でなく上限以内で制御文字を含まない、ポートが 0 でない、
/// latency が範囲内、stream ID が上限以内で制御文字を含まない、passphrase が 10〜79 バイトで
/// 制御文字を含まない）。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_valid_stream_target(const StreamTarget& target) noexcept;

/// 宛先の設定（passphrase を除く）として受け付けられるか（ホスト名が上限以内で制御文字を含まない、
/// ポートが 0 でない、latency が範囲内、stream ID が上限以内で制御文字を含まない）。ホスト名は
/// 空でもよい（未設定。保存する設定はこの状態からも始まる）。passphrase は見ない。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_valid_stream_settings(const StreamTarget& target) noexcept;

/// passphrase として受け付けられるか（10〜79 バイトで、制御文字を含まない）。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_valid_stream_passphrase(const std::string& passphrase) noexcept;

/// 外部出力の状態の知らせ。
enum class StreamEvent {
    kStarted,        ///< 受信側に接続し、送り始めた
    kStopped,        ///< 求めに応じて止めた
    kFailed,         ///< 接続できないか、続けられずに止めた
    kTestSucceeded,  ///< 接続テスト: 受信側に接続できた（すぐに切る）
    kTestFailed,     ///< 接続テスト: 接続できなかった
};

/// 外部出力を始められなかったか、続けられなかった理由。どれも音声の処理は止めない。
enum class StreamFailure {
    kResolveFailed,  ///< 宛先のホスト名を解決できない
    kConnectFailed,  ///< 受信側が応答しない（待ち受けていない、ファイアウォール）
    /// 受信側に断られた（passphrase か鍵長の不一致、受信側が暗号化していない、stream ID を
    /// 受け付けない）
    kRejected,
    kConnectionLost,      ///< 送信中に接続が切れた
    kEncoderUnavailable,  ///< H.264 か AAC のエンコーダーがこの PC にない
    kEncodeFailed,        ///< エンコードに失敗した
    kDeviceLost,          ///< GPU のデバイスが失われた
};

}  // namespace vocroz::video
