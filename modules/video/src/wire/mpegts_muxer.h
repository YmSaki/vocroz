// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の外部出力の MPEG-TS（ISO/IEC 13818-1）のバイト列の組み立て
// （docs/adr/0046-video-architecture.md の「外部出力」）。
//
// - 番組は 1 つ（program_number 1）。PMT の PID は kTsPmtPid、映像（H.264、stream_type 0x1B）は
//   kTsVideoPid、音声（ADTS の AAC、stream_type 0x0F）は kTsAudioPid。PCR は映像の PID に載せる
// - IDR フレームの前ごとに PAT と PMT を置く。受信側が途中から受けても、次の IDR で番組の構成と
//   SPS、PPS がそろい、そこから復号できる
// - 映像はアクセスユニット 1 つを 1 つの PES にする。先頭にアクセスユニットの区切り（AUD）を置き、
//   IDR フレームに SPS と PPS がなければ、前に受けたものを足す（エンコーダーが最初の IDR にしか
//   SPS と PPS を付けないことがあるため）
// - 音声は AAC の生のフレーム 1 つを ADTS のヘッダー付きで 1 つの PES にする
// - 映像の PES の先頭のパケットに PCR を載せる。PCR は表示の時刻より kTsPcrLead だけ前にする
//
// 外部の入力を読まない、決まったバイト列の組み立てなので、ライブラリを使わずにここに書く。
// OS に依存せず、Linux の CI で単体テストとファジングをする。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "detail/h264_nal_utils.h"

namespace vocroz::video::wire {

/// TS パケットの大きさ（バイト）。
inline constexpr std::size_t kTsPacketBytes = 188;
/// TS パケットの先頭の同期バイト。
inline constexpr std::uint8_t kTsSyncByte = 0x47;
/// PAT の PID（規格で決まっている）。
inline constexpr std::uint16_t kTsPatPid = 0x0000;
/// PMT、映像、音声の PID。0x0010〜0x1FFE の自由に使える範囲から、配信ソフトと放送機器で
/// よく使われる値を選ぶ。
inline constexpr std::uint16_t kTsPmtPid = 0x1000;
inline constexpr std::uint16_t kTsVideoPid = 0x0100;
inline constexpr std::uint16_t kTsAudioPid = 0x0101;
/// 番組番号。
inline constexpr std::uint16_t kTsProgramNumber = 1;
/// PMT の stream_type（H.264 と、ADTS の AAC）。
inline constexpr std::uint8_t kTsStreamTypeH264 = 0x1B;
inline constexpr std::uint8_t kTsStreamTypeAdtsAac = 0x0F;
/// PES の stream_id（映像と音声の最初の番号）。
inline constexpr std::uint8_t kTsVideoStreamId = 0xE0;
inline constexpr std::uint8_t kTsAudioStreamId = 0xC0;
/// PTS と PCR の基の刻み（1 秒あたり）。
inline constexpr std::uint64_t kTsClockRate = 90000;
/// PTS と PCR の基は 33 ビットで、超えたら 0 に戻る。
inline constexpr std::uint64_t kTsTimestampMask = (std::uint64_t{1} << 33) - 1;
/// PCR を表示の時刻（PTS）より前にする幅（90 kHz の刻みで 200 ms）。受信側のデコーダーは、PCR が
/// PTS に追いつくまで待ってから表示する。映像と音声のエンコーダーの遅れの差（AAC の 1 フレームと
/// 先頭の遅れ、音声のリングの読み取りの周期、写像の揺れ）は数十 ms なので、その数倍の余裕を見て、
/// 音声の PES が PCR より後ろ（遅れて届いた）にならないようにする。大きくすると受信側の遅れが
/// 増える。
inline constexpr std::uint64_t kTsPcrLead = kTsClockRate / 5;
/// ADTS のヘッダーの大きさ（CRC なし）。
inline constexpr std::size_t kAdtsHeaderBytes = 7;
/// ADTS のフレームの長さの欄（13 ビット）の上限。ヘッダーを含む。
inline constexpr std::size_t kMaxAdtsFrameBytes = 0x1FFF;

/// MPEG-TS の多重化。パケットの連続性カウンターと、直前の SPS と PPS を覚える。
/// スレッド安全性: 1 つのスレッド（pa-video の外部出力の送信スレッド）からだけ使う。
class MpegTsMuxer {
public:
    /// 映像のアクセスユニット 1 つを TS パケットにして out の後ろに足す。IDR フレームなら、前に
    /// PAT と PMT を置く。
    /// @param annexb H.264 のアクセスユニット（Annex B）
    /// @param pts    表示の時刻（90 kHz、下位 33 ビットを使う）。B フレームを使わないので
    ///               デコードの時刻と同じ
    /// @param idr    IDR フレーム
    /// @param out    TS パケットの書き先（188 バイトの倍数が足される）
    /// @return 足したら true。NAL ユニットがないか、IDR フレームなのに SPS と PPS がまだ一度も
    ///         ないときは、何も足さずに false
    bool write_video(std::span<const std::uint8_t> annexb, std::uint64_t pts, bool idr,
                     std::vector<std::uint8_t>& out);

    /// 音声のフレーム 1 つ（AAC-LC の生のフレーム、48 kHz、ステレオ）を ADTS にして、TS パケットを
    /// out の後ろに足す。
    /// @param raw_aac AAC の生のフレーム
    /// @param pts     表示の時刻（90 kHz、下位 33 ビットを使う）
    /// @param out     TS パケットの書き先
    /// @return 足したら true。空か、ADTS に入らない大きさなら、何も足さずに false
    bool write_audio(std::span<const std::uint8_t> raw_aac, std::uint64_t pts,
                     std::vector<std::uint8_t>& out);

private:
    void write_psi(std::uint16_t pid, std::span<const std::uint8_t> section,
                   std::vector<std::uint8_t>& out);
    void write_pes(std::uint16_t pid, std::span<const std::uint8_t> pes,
                   std::optional<std::uint64_t> pcr, bool random_access,
                   std::vector<std::uint8_t>& out);
    std::uint8_t next_counter(std::uint16_t pid) noexcept;

    std::uint8_t pat_counter_ = 0;
    std::uint8_t pmt_counter_ = 0;
    std::uint8_t video_counter_ = 0;
    std::uint8_t audio_counter_ = 0;
    std::optional<detail::ParameterSets> parameter_sets_;
};

/// MPEG-2 の CRC-32（多項式 0x04C11DB7、初期値 0xFFFFFFFF、反転なし）。PSI のセクションの末尾に
/// 付ける。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::uint32_t mpeg_crc32(std::span<const std::uint8_t> bytes) noexcept;

}  // namespace vocroz::video::wire
