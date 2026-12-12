// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画ファイル（fragmented MP4）の読み取り（docs/adr/0046-video-architecture.md の
// 「コンテナと異常終了からの復旧」）。実装は src/wire/fmp4_reader.cpp にあり、ボックスの種類と
// 約束は書き出し（src/wire/fmp4_writer）と同じ定義（src/wire/fmp4_boxes.h）を使う。
//
// - scan_fmp4(): 異常終了で書きかけになったファイルの、再生できる部分の長さを求める。
//   ftyp と moov の後に、moof と、それが指すサンプルをすべて含む mdat の組がそろったところまでを
//   数え、最後の完全なフラグメントの後ろ（書きかけの moof や mdat）は数えない
// - read_fmp4_timeline(): トラックごとのサンプルの時刻と長さを読む。A/V 同期の計測
//   （tests/tools/av-sync）が、フレームごとの表示の時刻を知るために使う
//
// ファイルは壊れているかもしれない外部の入力として扱い、ボックスの長さと入れ子、サンプルの
// 位置がファイルとボックスの中に収まることを確かめてから使う（AGENTS.md 6.3）。読む量には上限を
// 置き、大きな値の欄でメモリを使い切らない。上限を超える moof とサンプルの数は、書きかけと同じく
// そこで読むのをやめる。
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "vocroz/common/result.h"

namespace vocroz::video {

/// ファイルの offset から out の大きさだけ読む関数。読めなければ false を返す。
using Fmp4ReadAt = std::function<bool(std::uint64_t offset, std::span<std::uint8_t> out)>;

/// 読み取りの失敗。
enum class Fmp4ReadError {
    kReadFailed,     ///< ファイルを読めない
    kNoInitSegment,  ///< ftyp と完全な moov
                     ///< で始まっていない（録画のファイルでないか、頭が書けていない）
    kMalformed,  ///< 頭のボックス（moov）の中身が形式に合わない
    kTooLarge,   ///< moov が読み取りの上限を超えている
};

/// 再生できる部分の調べた結果。
struct Fmp4Layout {
    /// 再生できる部分の長さ（バイト）。ファイルの先頭からこの長さまでを残せば再生できる。
    std::uint64_t complete_bytes = 0;
    /// 完全なフラグメントの数。
    std::size_t fragments = 0;
    /// 正常に閉じた印（mfra）まで完全にある。
    bool finished = false;

    friend bool operator==(const Fmp4Layout&, const Fmp4Layout&) = default;
};

/// 再生できる部分の長さを調べる。
/// @param file_size ファイルの大きさ
/// @param read_at   ファイルを読む関数
/// @return 調べた結果。頭（ftyp と moov）が完全でなければ kNoInitSegment か kMalformed
/// スレッド安全性: 状態を持たないので、どのスレッドからも呼び出し可能。
[[nodiscard]] common::Result<Fmp4Layout, Fmp4ReadError> scan_fmp4(std::uint64_t file_size,
                                                                  const Fmp4ReadAt& read_at);

/// サンプル 1 つの時刻と大きさ。
struct Fmp4SampleInfo {
    /// デコードの時刻（トラックのメディアの時間）。
    std::uint64_t decode_time = 0;
    std::uint32_t duration = 0;
    std::uint32_t size = 0;
    /// データのファイルの中の位置。
    std::uint64_t offset = 0;
    /// 単独で復号できる。
    bool sync = false;

    friend bool operator==(const Fmp4SampleInfo&, const Fmp4SampleInfo&) = default;
};

/// トラック 1 本の時刻の情報。
struct Fmp4TrackTimeline {
    std::uint32_t track_id = 0;
    /// ハンドラーの種類（'vide' か 'soun' の 4 文字を 32 ビットにした値）。
    std::uint32_t handler = 0;
    /// メディアの時間の単位（1 秒あたり）。
    std::uint32_t timescale = 0;
    /// 編集リストで表示を始めるメディアの時刻（編集リストがなければ 0）。表示の時刻は
    /// decode_time - media_start になる（B フレームを使わないので、デコードと表示の順は同じ）。
    std::int64_t media_start = 0;
    /// サンプル（デコードの順）。
    std::vector<Fmp4SampleInfo> samples;

    friend bool operator==(const Fmp4TrackTimeline&, const Fmp4TrackTimeline&) = default;
};

/// ファイルのトラックの時刻の情報。
struct Fmp4Timeline {
    /// moov に書かれた順のトラック。
    std::vector<Fmp4TrackTimeline> tracks;

    /// ハンドラーの種類が handler の最初のトラック。なければ nullptr。
    [[nodiscard]] const Fmp4TrackTimeline* find(std::uint32_t handler) const noexcept;

    friend bool operator==(const Fmp4Timeline&, const Fmp4Timeline&) = default;
};

/// 'vide' と 'soun' のハンドラーの種類。
inline constexpr std::uint32_t kFmp4VideoHandler = 0x76696465;
inline constexpr std::uint32_t kFmp4SoundHandler = 0x736F756E;

/// 再生できる部分（scan_fmp4() の complete_bytes まで）のサンプルの時刻を読む。
/// @param file_size ファイルの大きさ
/// @param read_at   ファイルを読む関数
/// @return 時刻の情報。頭が完全でなければ kNoInitSegment か kMalformed
/// スレッド安全性: 状態を持たないので、どのスレッドからも呼び出し可能。
[[nodiscard]] common::Result<Fmp4Timeline, Fmp4ReadError> read_fmp4_timeline(
    std::uint64_t file_size, const Fmp4ReadAt& read_at);

/// メモリの上のバイト列を読む関数を作る（テストと、小さなファイルの読み取り）。
/// @param bytes 読むバイト列。返した関数より長く生存させる
[[nodiscard]] Fmp4ReadAt make_memory_read_at(std::span<const std::uint8_t> bytes);

}  // namespace vocroz::video
