// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画ファイル（fragmented MP4、ISO/IEC 14496-12 と 14496-15）のバイト列の組み立て
// （docs/adr/0046-video-architecture.md の「コンテナと異常終了からの復旧」）。
//
// - ファイルの頭（init_segment()）は ftyp と、サンプルを持たない moov（mvex つき）。映像
//   （H.264、トラック 1）と音声（AAC-LC、トラック 2）の 2 本のトラックを持つ
// - 以後はフラグメント（fragment()）ごとに moof と mdat の組を書く。どのフラグメントも
//   IDR フレームから始めるので、書けたフラグメントまでで再生できる
// - 正常に止めたときだけ、最後に mfra（ランダムアクセスの索引）を書く（finish()）
// - 時間の単位（timescale）は映像も音声も kVideoTimescale（48000）。音声のサンプル位置をそのまま、
//   映像の時刻を丸めずに書ける
// - 音声のエンコーダーの先頭の遅れ（priming）は、音声のトラックの編集リスト（elst）で飛ばす。
//   再生ソフトは先頭の priming のサンプルを表示の時間に含めず、映像と音声の頭がそろう
//
// 外部の入力を読まない、決まったバイト列の組み立てなので、ライブラリを使わずにここに書く。
// OS に依存せず、Linux の CI で単体テストし、読み取り（fmp4_reader）で読み戻して確かめる。
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "vocroz/video/geometry.h"

#include "detail/h264_nal_utils.h"

namespace vocroz::video::wire {

/// 映像のトラックの設定。
struct Fmp4VideoTrack {
    /// 画素の大きさ。
    Size size;
    /// SPS と PPS（avcC に書く）。
    detail::ParameterSets parameter_sets;
    /// 平均のビットレート（bps）。
    std::uint32_t bitrate = 0;
};

/// 音声のトラックの設定（AAC-LC、48 kHz、ステレオ）。
struct Fmp4AudioTrack {
    /// 平均のビットレート（bps）。
    std::uint32_t bitrate = 0;
    /// エンコーダーの先頭の遅れ（サンプル）。編集リストで飛ばす。
    std::uint32_t priming = 0;
};

/// フラグメントの中のサンプル 1 つ。
struct Fmp4Sample {
    /// サンプルのバイト列。映像は長さを前に付けた NAL ユニット（AVCC）。
    std::span<const std::uint8_t> data;
    /// 長さ（kVideoTimescale の刻み）。
    std::uint32_t duration = 0;
    /// 単独で復号できる（映像の IDR）。音声は常に true として書く。
    bool sync = false;
};

/// トラック 1 本の、フラグメントに入れるサンプルの並び。
struct Fmp4Run {
    /// 最初のサンプルのデコードの時刻（トラックのメディアの時間、kVideoTimescale の刻み）。
    std::uint64_t base_decode_time = 0;
    std::span<const Fmp4Sample> samples;
};

/// fragmented MP4 のバイト列の組み立て。書いたバイト数を数え、mfra に各フラグメントの位置を書く。
/// スレッド安全性: 1 つのスレッドからだけ使う。
class Fmp4Writer {
public:
    Fmp4Writer(Fmp4VideoTrack video, Fmp4AudioTrack audio);

    /// ファイルの頭（ftyp と moov）。最初に 1 回だけ書く。
    [[nodiscard]] std::vector<std::uint8_t> init_segment();

    /// フラグメント（moof と mdat）。映像のサンプルは 1 つ以上で、最初は IDR であること。
    /// 音声のサンプルが空なら、音声のトラックの traf を書かない。
    /// @param video 映像のサンプル
    /// @param audio 音声のサンプル
    [[nodiscard]] std::vector<std::uint8_t> fragment(const Fmp4Run& video, const Fmp4Run& audio);

    /// 正常に閉じるときの索引（mfra）。最後に 1 回だけ書く。
    [[nodiscard]] std::vector<std::uint8_t> finish();

    /// ここまでに組み立てたバイト数（ファイルの中の次の位置）。
    [[nodiscard]] std::uint64_t bytes_written() const noexcept {
        return offset_;
    }

private:
    /// 映像の同期サンプル（各フラグメントの先頭）の索引の 1 件。
    struct RandomAccessEntry {
        std::uint64_t time = 0;
        std::uint64_t moof_offset = 0;
    };

    Fmp4VideoTrack video_;
    Fmp4AudioTrack audio_;
    std::uint64_t offset_ = 0;
    std::uint32_t sequence_ = 0;
    std::vector<RandomAccessEntry> random_access_;
};

}  // namespace vocroz::video::wire
