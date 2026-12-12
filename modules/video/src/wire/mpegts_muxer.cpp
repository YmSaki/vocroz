// SPDX-License-Identifier: AGPL-3.0-only
//
// mpegts_muxer.h の実装。TS パケットの形（ISO/IEC 13818-1）:
//
//   ヘッダー（4 バイト）: 0x47、TEI(1) PUSI(1) 優先度(1) PID(13)、スクランブル(2) 適応フィールドの
//   有無(2) 連続性カウンター(4)
//   適応フィールド（あれば）: 長さ(8)、印(8)、PCR(48)、詰め物（0xFF）
//   ペイロード: PSI のセクション（先頭に pointer_field）か PES

#include "wire/mpegts_muxer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace vocroz::video::wire {
namespace {

// TS パケットのヘッダーの大きさ。
constexpr std::size_t kHeaderBytes = 4;
// 適応フィールドの長さの欄と印の欄。
constexpr std::size_t kAdaptationBaseBytes = 2;
// PCR の欄（基 33 ビット、予約 6 ビット、拡張 9 ビット）。
constexpr std::size_t kPcrBytes = 6;
// 適応フィールドの印（random_access_indicator と PCR_flag）。
constexpr std::uint8_t kRandomAccessFlag = 0x40;
constexpr std::uint8_t kPcrFlag = 0x10;
// adaptation_field_control の値（ペイロードだけ、適応フィールドとペイロード）。
constexpr std::uint8_t kPayloadOnly = 0x10;
constexpr std::uint8_t kAdaptationAndPayload = 0x30;
// payload_unit_start_indicator。
constexpr std::uint8_t kPayloadStart = 0x40;
constexpr std::uint8_t kStuffingByte = 0xFF;
// PSI のテーブルの ID。
constexpr std::uint8_t kPatTableId = 0x00;
constexpr std::uint8_t kPmtTableId = 0x02;
// transport_stream_id。番組が 1 つなので値に意味はなく、1 にする。
constexpr std::uint16_t kTransportStreamId = 1;
// section_syntax_indicator と予約の '0' と '11'（section_length の上位 4 ビットの上）。
constexpr std::uint8_t kSectionSyntax = 0xB0;
// 予約ビットが立った version_number 0、current_next_indicator 1。
constexpr std::uint8_t kVersionCurrent = 0xC1;
// 13 ビットの PID の前の予約の 3 ビット、12 ビットの長さの前の予約の 4 ビット。
constexpr std::uint8_t kReserved3 = 0xE0;
constexpr std::uint8_t kReserved4 = 0xF0;
constexpr std::uint8_t kPidHighMask = 0x1F;
constexpr std::uint8_t kCounterMask = 0x0F;
// PES のヘッダーの印（'10'、data_alignment_indicator）と、PTS だけを持つ印。
constexpr std::uint8_t kPesFlagsAligned = 0x84;
constexpr std::uint8_t kPesPtsOnly = 0x80;
// PTS の欄（5 バイト）。先頭の 4 ビットは PTS だけのときの '0010'。
constexpr std::size_t kPtsBytes = 5;
constexpr std::uint8_t kPtsPrefix = 0x20;
// PES のヘッダーの固定の部分（開始コード 3、stream_id 1、長さ 2、印 2、ヘッダーの長さ 1）。
constexpr std::size_t kPesFixedBytes = 9;
// PES_packet_length に入る上限。映像はこれを超えるので 0（長さを決めない）にする。
constexpr std::size_t kMaxPesPacketLength = 0xFFFF;
// アクセスユニットの区切り（AUD、primary_pic_type 7 = すべての種類）。
constexpr std::array<std::uint8_t, 6> kAccessUnitDelimiter{0x00, 0x00, 0x00, 0x01, 0x09, 0xF0};
constexpr std::array<std::uint8_t, 4> kStartCode{0x00, 0x00, 0x00, 0x01};
// ADTS の固定の値: 同期語と MPEG-4、層 0、CRC なし。プロファイル LC（オブジェクトの種類 2 から
// 1 を引いた値）、48 kHz のサンプリング周波数の番号 3、チャンネル構成 2（ステレオ）。
constexpr std::uint8_t kAdtsSync0 = 0xFF;
constexpr std::uint8_t kAdtsSync1 = 0xF1;
constexpr std::uint8_t kAdtsProfileLc = 1;
constexpr std::uint8_t kAdtsSampleRate48k = 3;
constexpr std::uint8_t kAdtsChannels = 2;
// バッファの充足度の欄の 0x7FF（可変のビットレート）。
constexpr std::uint16_t kAdtsBufferFullness = 0x7FF;
// MPEG-2 の CRC-32 の多項式。
constexpr std::uint32_t kCrcPolynomial = 0x04C11DB7;

void put16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

void put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
    }
}

// PTS の 5 バイト（3、15、15 ビットに分け、それぞれの後ろに印の 1 を置く）。
void put_pts(std::vector<std::uint8_t>& out, std::uint64_t pts) {
    pts &= kTsTimestampMask;
    out.push_back(static_cast<std::uint8_t>(kPtsPrefix | ((pts >> 29) & 0x0E) | 0x01));
    out.push_back(static_cast<std::uint8_t>((pts >> 22) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(((pts >> 14) & 0xFE) | 0x01));
    out.push_back(static_cast<std::uint8_t>((pts >> 7) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(((pts << 1) & 0xFE) | 0x01));
}

// PES のヘッダー。payload_bytes は PES のヘッダーの後ろのバイト数。
std::vector<std::uint8_t> pes_header(std::uint8_t stream_id, std::uint64_t pts,
                                     std::size_t payload_bytes) {
    std::vector<std::uint8_t> pes;
    pes.reserve(kPesFixedBytes + kPtsBytes + payload_bytes);
    pes.insert(pes.end(), {0x00, 0x00, 0x01, stream_id});
    // PES_packet_length は stream_id の後ろの長さ（印 2、ヘッダーの長さ 1、PTS、ペイロード）。
    const std::size_t length = 3 + kPtsBytes + payload_bytes;
    put16(pes, length > kMaxPesPacketLength ? 0 : static_cast<std::uint16_t>(length));
    pes.push_back(kPesFlagsAligned);
    pes.push_back(kPesPtsOnly);
    pes.push_back(static_cast<std::uint8_t>(kPtsBytes));
    put_pts(pes, pts);
    return pes;
}

}  // namespace

std::uint32_t mpeg_crc32(std::span<const std::uint8_t> bytes) noexcept {
    std::uint32_t crc = 0xFFFFFFFF;
    for (const auto byte : bytes) {
        crc ^= static_cast<std::uint32_t>(byte) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80000000U) != 0 ? (crc << 1) ^ kCrcPolynomial : crc << 1;
        }
    }
    return crc;
}

bool MpegTsMuxer::write_video(std::span<const std::uint8_t> annexb, std::uint64_t pts, bool idr,
                              std::vector<std::uint8_t>& out) {
    const auto nals = detail::split_annexb(annexb);
    if (nals.empty()) {
        return false;
    }
    if (idr) {
        if (const auto sets = detail::find_parameter_sets(annexb)) {
            parameter_sets_ = *sets;
        }
        if (!parameter_sets_) {
            // SPS と PPS がなければ受信側は復号を始められない。
            return false;
        }
    }
    bool has_sps = false;
    for (const auto nal : nals) {
        has_sps = has_sps || detail::nal_type(nal) == detail::kNalTypeSps;
    }
    std::vector<std::uint8_t> au(kAccessUnitDelimiter.begin(), kAccessUnitDelimiter.end());
    au.reserve(annexb.size() + kAccessUnitDelimiter.size() + 64);
    const auto append_nal = [&au](std::span<const std::uint8_t> nal) {
        au.insert(au.end(), kStartCode.begin(), kStartCode.end());
        au.insert(au.end(), nal.begin(), nal.end());
    };
    if (idr && !has_sps) {
        append_nal(parameter_sets_->sps);
        append_nal(parameter_sets_->pps);
    }
    for (const auto nal : nals) {
        // 区切りは先頭に 1 つだけ置く。
        if (detail::nal_type(nal) != detail::kNalTypeAccessUnitDelimiter) {
            append_nal(nal);
        }
    }

    if (idr) {
        // PAT: 番組 1 つと、その PMT の PID。
        std::vector<std::uint8_t> pat{kPatTableId};
        const std::size_t pat_length = 5 + 4 + 4;  // 固定の欄 5、番組 4、CRC 4
        pat.push_back(static_cast<std::uint8_t>(kSectionSyntax | (pat_length >> 8)));
        pat.push_back(static_cast<std::uint8_t>(pat_length & 0xFF));
        put16(pat, kTransportStreamId);
        pat.insert(pat.end(), {kVersionCurrent, 0x00, 0x00});
        put16(pat, kTsProgramNumber);
        pat.push_back(static_cast<std::uint8_t>(kReserved3 | (kTsPmtPid >> 8)));
        pat.push_back(static_cast<std::uint8_t>(kTsPmtPid & 0xFF));
        put32(pat, mpeg_crc32(pat));
        write_psi(kTsPatPid, pat, out);

        // PMT: PCR の PID と、映像と音声の 2 本のストリーム。
        std::vector<std::uint8_t> pmt{kPmtTableId};
        const std::size_t pmt_length = 9 + 5 * 2 + 4;  // 固定の欄 9、ストリーム 5 × 2、CRC 4
        pmt.push_back(static_cast<std::uint8_t>(kSectionSyntax | (pmt_length >> 8)));
        pmt.push_back(static_cast<std::uint8_t>(pmt_length & 0xFF));
        put16(pmt, kTsProgramNumber);
        pmt.insert(pmt.end(), {kVersionCurrent, 0x00, 0x00});
        pmt.push_back(static_cast<std::uint8_t>(kReserved3 | (kTsVideoPid >> 8)));
        pmt.push_back(static_cast<std::uint8_t>(kTsVideoPid & 0xFF));
        pmt.insert(pmt.end(), {kReserved4, 0x00});  // program_info_length 0
        for (const auto& [type, pid] : {std::pair{kTsStreamTypeH264, kTsVideoPid},
                                        std::pair{kTsStreamTypeAdtsAac, kTsAudioPid}}) {
            pmt.push_back(type);
            pmt.push_back(static_cast<std::uint8_t>(kReserved3 | (pid >> 8)));
            pmt.push_back(static_cast<std::uint8_t>(pid & 0xFF));
            pmt.insert(pmt.end(), {kReserved4, 0x00});  // ES_info_length 0
        }
        put32(pmt, mpeg_crc32(pmt));
        write_psi(kTsPmtPid, pmt, out);
    }

    auto pes = pes_header(kTsVideoStreamId, pts, au.size());
    pes.insert(pes.end(), au.begin(), au.end());
    const std::uint64_t pcr = (pts - kTsPcrLead) & kTsTimestampMask;
    write_pes(kTsVideoPid, pes, pcr, idr, out);
    return true;
}

bool MpegTsMuxer::write_audio(std::span<const std::uint8_t> raw_aac, std::uint64_t pts,
                              std::vector<std::uint8_t>& out) {
    const std::size_t frame_bytes = kAdtsHeaderBytes + raw_aac.size();
    if (raw_aac.empty() || frame_bytes > kMaxAdtsFrameBytes) {
        return false;
    }
    auto pes = pes_header(kTsAudioStreamId, pts, frame_bytes);
    pes.push_back(kAdtsSync0);
    pes.push_back(kAdtsSync1);
    pes.push_back(static_cast<std::uint8_t>((kAdtsProfileLc << 6) | (kAdtsSampleRate48k << 2) |
                                            (kAdtsChannels >> 2)));
    pes.push_back(static_cast<std::uint8_t>(((kAdtsChannels & 0x03) << 6) | (frame_bytes >> 11)));
    pes.push_back(static_cast<std::uint8_t>((frame_bytes >> 3) & 0xFF));
    pes.push_back(
        static_cast<std::uint8_t>(((frame_bytes & 0x07) << 5) | (kAdtsBufferFullness >> 6)));
    // バッファの充足度の下位 6 ビットと、number_of_raw_data_blocks_in_frame の 0。
    pes.push_back(static_cast<std::uint8_t>((kAdtsBufferFullness & 0x3F) << 2));
    pes.insert(pes.end(), raw_aac.begin(), raw_aac.end());
    write_pes(kTsAudioPid, pes, std::nullopt, false, out);
    return true;
}

void MpegTsMuxer::write_psi(std::uint16_t pid, std::span<const std::uint8_t> section,
                            std::vector<std::uint8_t>& out) {
    // セクションは 1 つのパケットに収まる大きさ（PAT と PMT は数十バイト）。
    const std::size_t start = out.size();
    out.push_back(kTsSyncByte);
    out.push_back(static_cast<std::uint8_t>(kPayloadStart | ((pid >> 8) & kPidHighMask)));
    out.push_back(static_cast<std::uint8_t>(pid & 0xFF));
    out.push_back(static_cast<std::uint8_t>(kPayloadOnly | next_counter(pid)));
    out.push_back(0x00);  // pointer_field
    out.insert(out.end(), section.begin(), section.end());
    out.resize(start + kTsPacketBytes, kStuffingByte);
}

void MpegTsMuxer::write_pes(std::uint16_t pid, std::span<const std::uint8_t> pes,
                            std::optional<std::uint64_t> pcr, bool random_access,
                            std::vector<std::uint8_t>& out) {
    std::size_t offset = 0;
    bool first = true;
    while (offset < pes.size()) {
        const bool with_pcr = first && pcr.has_value();
        const bool with_flags = with_pcr || (first && random_access);
        // 適応フィールドの最小の大きさ（PCR か印があるときだけ置く）。
        std::size_t adaptation = 0;
        if (with_flags) {
            adaptation = kAdaptationBaseBytes + (with_pcr ? kPcrBytes : 0);
        }
        const std::size_t room = kTsPacketBytes - kHeaderBytes - adaptation;
        const std::size_t remaining = pes.size() - offset;
        // 最後のパケットは、余りを適応フィールドの詰め物で埋めて 188 バイトにする。
        if (remaining < room) {
            adaptation += room - remaining;
        }
        const std::size_t payload = std::min(remaining, room);

        const std::size_t start = out.size();
        out.push_back(kTsSyncByte);
        out.push_back(
            static_cast<std::uint8_t>((first ? kPayloadStart : 0) | ((pid >> 8) & kPidHighMask)));
        out.push_back(static_cast<std::uint8_t>(pid & 0xFF));
        out.push_back(static_cast<std::uint8_t>(
            (adaptation > 0 ? kAdaptationAndPayload : kPayloadOnly) | next_counter(pid)));
        if (adaptation > 0) {
            // 長さの欄は自分を含まない。1 バイトだけの詰め物は長さ 0 の適応フィールドになる。
            out.push_back(static_cast<std::uint8_t>(adaptation - 1));
            if (adaptation > 1) {
                std::uint8_t flags = 0;
                if (with_pcr) {
                    flags |= kPcrFlag;
                }
                if (first && random_access) {
                    flags |= kRandomAccessFlag;
                }
                out.push_back(flags);
                if (with_pcr) {
                    const std::uint64_t base = *pcr & kTsTimestampMask;
                    out.push_back(static_cast<std::uint8_t>(base >> 25));
                    out.push_back(static_cast<std::uint8_t>((base >> 17) & 0xFF));
                    out.push_back(static_cast<std::uint8_t>((base >> 9) & 0xFF));
                    out.push_back(static_cast<std::uint8_t>((base >> 1) & 0xFF));
                    // 基の最下位ビット、予約の 6 ビット、拡張（0）の上位 1 ビット。
                    out.push_back(static_cast<std::uint8_t>(((base & 0x01) << 7) | 0x7E));
                    out.push_back(0x00);
                }
            }
            out.resize(start + kHeaderBytes + adaptation, kStuffingByte);
        }
        out.insert(out.end(), pes.begin() + static_cast<std::ptrdiff_t>(offset),
                   pes.begin() + static_cast<std::ptrdiff_t>(offset + payload));
        offset += payload;
        first = false;
    }
}

std::uint8_t MpegTsMuxer::next_counter(std::uint16_t pid) noexcept {
    std::uint8_t* counter = &audio_counter_;
    if (pid == kTsPatPid) {
        counter = &pat_counter_;
    } else if (pid == kTsPmtPid) {
        counter = &pmt_counter_;
    } else if (pid == kTsVideoPid) {
        counter = &video_counter_;
    }
    const std::uint8_t value = *counter;
    *counter = static_cast<std::uint8_t>((value + 1) & kCounterMask);
    return value;
}

}  // namespace vocroz::video::wire
