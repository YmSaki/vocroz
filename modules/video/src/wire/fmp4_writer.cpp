// SPDX-License-Identifier: AGPL-3.0-only
//
// fmp4_writer.h の実装。ボックスの並びは次のとおり（字下げは入れ子）。
//
//   ftyp
//   moov
//     mvhd
//     trak（映像）  tkhd, mdia(mdhd, hdlr, minf(vmhd, dinf(dref(url)), stbl(stsd(avc1(avcC)),
//                   stts, stsc, stsz, stco)))
//     trak（音声）  tkhd, edts(elst), mdia(mdhd, hdlr, minf(smhd, dinf, stbl(stsd(mp4a(esds)),
//     ...))) mvex          trex（映像）, trex（音声）
//   moof            mfhd, traf（映像: tfhd, tfdt, trun）, traf（音声: tfhd, tfdt, trun）
//   mdat            映像のサンプル、音声のサンプルの順
//   ...（moof と mdat の組を繰り返す）
//   mfra            tfra（映像）, mfro
//
// moov の表（stts など）は空で、サンプルはすべてフラグメントに書く。長さ（duration）の欄は、
// 書き始めたときには分からないので 0 にする（フラグメントから求めてもらう）。

#include "wire/fmp4_writer.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "vocroz/video/constants.h"

#include "wire/fmp4_boxes.h"

namespace vocroz::video::wire {
namespace {

// 固定小数点の 1.0（16.16）と 8.8 の 1.0。
constexpr std::uint32_t kFixed16One = 0x00010000;
constexpr std::uint16_t kFixed8One = 0x0100;
// 単位行列（mvhd と tkhd）。最後の 1.0 は 2.30 の固定小数点。
constexpr std::array<std::uint32_t, 9> kUnityMatrix{kFixed16One, 0, 0, 0,         kFixed16One,
                                                    0,           0, 0, 0x40000000};
// 言語の欄の "und"（ISO 639-2/T を 5 ビットずつ詰めた値）。
constexpr std::uint16_t kLanguageUndetermined = 0x55C4;
// 画素の密度の既定値（72 dpi、16.16）。
constexpr std::uint32_t kResolution72Dpi = 0x00480000;
// 映像のサンプル記述の色の深さ（24 ビット）と、pre_defined の -1。
constexpr std::uint16_t kVideoDepth = 0x0018;
constexpr std::uint16_t kPreDefinedMinusOne = 0xFFFF;
// 音声のサンプル記述のサンプルの大きさ（ビット）。AAC では意味を持たないが、慣例の 16 を書く。
constexpr std::uint16_t kAudioSampleSize = 16;
constexpr std::uint16_t kAudioChannels = 2;
// ES_Descriptor の中の記述子の種類と値（ISO/IEC 14496-1）。
constexpr std::uint8_t kTagEsDescriptor = 0x03;
constexpr std::uint8_t kTagDecoderConfig = 0x04;
constexpr std::uint8_t kTagDecoderSpecificInfo = 0x05;
constexpr std::uint8_t kTagSlConfig = 0x06;
// objectTypeIndication の MPEG-4 Audio と、streamType の AudioStream（上位 6 ビット）と upStream 0
// と予約の 1。
constexpr std::uint8_t kObjectTypeMpeg4Audio = 0x40;
constexpr std::uint8_t kStreamTypeAudio = (0x05 << 2) | 0x01;
// SLConfigDescriptor の predefined = 2（MP4 ファイルで使う値）。
constexpr std::uint8_t kSlPredefinedMp4 = 0x02;
// AudioSpecificConfig: audioObjectType 2（AAC-LC）、samplingFrequencyIndex 3（48000 Hz）、
// channelConfiguration 2（ステレオ）を 5、4、4 ビットで詰め、残りの 3 ビットは 0。
constexpr std::array<std::uint8_t, 2> kAacLcStereo48kConfig{0x11, 0x90};
// avcC: configurationVersion 1、NAL の長さの欄を 4 バイト（lengthSizeMinusOne = 3 と予約の
// 6 ビット）、SPS の数 1（予約の 3 ビットと）、PPS の数 1。
constexpr std::uint8_t kAvcConfigurationVersion = 1;
constexpr std::uint8_t kAvcLengthSizeMinusOne = 0xFC | 0x03;
constexpr std::uint8_t kAvcOneSps = 0xE0 | 0x01;
constexpr std::uint8_t kAvcOnePps = 0x01;
// High 系のプロファイルの avcC に足す欄。合成の画素は NV12（4:2:0、8 ビット）なので、
// chroma_format_idc 1、ビット深度 8 を予約のビットとともに書き、SPS 拡張は 0 個。
constexpr std::uint8_t kAvcChroma420 = 0xFC | 0x01;
constexpr std::uint8_t kAvcBitDepth8 = 0xF8;
constexpr std::uint8_t kAvcNoSpsExt = 0x00;
// avcC の後ろに High 系の欄が要るプロファイル（ISO/IEC 14496-15 の 5.3.3.1.2）。
constexpr std::array<std::uint8_t, 4> kHighProfiles{100, 110, 122, 144};
// ハンドラーの名前（hdlr の name）。
constexpr std::string_view kVideoHandlerName = "VideoHandler";
constexpr std::string_view kSoundHandlerName = "SoundHandler";

// 大きさの欄を後から埋めるボックスの組み立て。
class BoxBuilder {
public:
    void u8(std::uint8_t v) {
        bytes_.push_back(v);
    }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v >> 8));
        u8(static_cast<std::uint8_t>(v));
    }
    void u24(std::uint32_t v) {
        u8(static_cast<std::uint8_t>(v >> 16));
        u16(static_cast<std::uint16_t>(v));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v >> 16));
        u16(static_cast<std::uint16_t>(v));
    }
    void u64(std::uint64_t v) {
        u32(static_cast<std::uint32_t>(v >> 32));
        u32(static_cast<std::uint32_t>(v));
    }
    void zeros(std::size_t count) {
        bytes_.insert(bytes_.end(), count, std::uint8_t{0});
    }
    void bytes(std::span<const std::uint8_t> data) {
        bytes_.insert(bytes_.end(), data.begin(), data.end());
    }
    void text(std::string_view s) {
        bytes_.insert(bytes_.end(), s.begin(), s.end());
    }

    // ボックスを始め、大きさの欄の位置を返す。
    [[nodiscard]] std::size_t begin(std::uint32_t type) {
        const std::size_t at = bytes_.size();
        u32(0);
        u32(type);
        return at;
    }
    // version と flags を持つボックス（FullBox）を始める。
    [[nodiscard]] std::size_t begin_full(std::uint32_t type, std::uint8_t version,
                                         std::uint32_t flags) {
        const std::size_t at = begin(type);
        u8(version);
        u24(flags);
        return at;
    }
    // ボックスを閉じ、大きさの欄を埋める。
    void end(std::size_t at) {
        patch_u32(at, static_cast<std::uint32_t>(bytes_.size() - at));
    }
    void patch_u32(std::size_t at, std::uint32_t v) {
        bytes_[at] = static_cast<std::uint8_t>(v >> 24);
        bytes_[at + 1] = static_cast<std::uint8_t>(v >> 16);
        bytes_[at + 2] = static_cast<std::uint8_t>(v >> 8);
        bytes_[at + 3] = static_cast<std::uint8_t>(v);
    }
    [[nodiscard]] std::size_t size() const noexcept {
        return bytes_.size();
    }
    [[nodiscard]] std::vector<std::uint8_t> take() {
        return std::move(bytes_);
    }

private:
    std::vector<std::uint8_t> bytes_;
};

void write_matrix(BoxBuilder& b) {
    for (const auto v : kUnityMatrix) {
        b.u32(v);
    }
}

void write_ftyp(BoxBuilder& b) {
    const auto box = b.begin(kBoxFtyp);
    // iso5 以降で、tfdt と default-base-is-moof を使うフラグメントを表せる。
    b.text("iso5");
    b.u32(512);
    b.text("iso5");
    b.text("iso6");
    b.text("mp41");
    b.end(box);
}

void write_mvhd(BoxBuilder& b) {
    const auto box = b.begin_full(kBoxMvhd, 0, 0);
    b.u32(0);  // creation_time
    b.u32(0);  // modification_time
    b.u32(static_cast<std::uint32_t>(kVideoTimescale));
    b.u32(0);  // duration（フラグメントから求める）
    b.u32(kFixed16One);
    b.u16(kFixed8One);
    b.zeros(2 + 8);
    write_matrix(b);
    b.zeros(6 * 4);            // pre_defined
    b.u32(kAudioTrackId + 1);  // next_track_ID
    b.end(box);
}

void write_tkhd(BoxBuilder& b, std::uint32_t track_id, bool audio, Size size) {
    // flags: track_enabled | track_in_movie。
    const auto box = b.begin_full(kBoxTkhd, 0, 0x000003);
    b.u32(0);  // creation_time
    b.u32(0);  // modification_time
    b.u32(track_id);
    b.u32(0);  // reserved
    b.u32(0);  // duration
    b.zeros(8);
    b.u16(0);  // layer
    b.u16(0);  // alternate_group
    b.u16(audio ? kFixed8One : 0);
    b.u16(0);
    write_matrix(b);
    b.u32(size.width << 16);
    b.u32(size.height << 16);
    b.end(box);
}

// 編集リスト。セグメントの長さ 0 は、フラグメントの続く限り全体を表す（長さを書き始めに
// 知らないため）。media_time のサンプルから表示を始める。
void write_edts(BoxBuilder& b, std::uint32_t media_time) {
    const auto edts = b.begin(kBoxEdts);
    const auto elst = b.begin_full(kBoxElst, 0, 0);
    b.u32(1);
    b.u32(0);  // segment_duration
    b.u32(media_time);
    b.u16(1);  // media_rate_integer
    b.u16(0);  // media_rate_fraction
    b.end(elst);
    b.end(edts);
}

void write_mdhd_hdlr(BoxBuilder& b, std::uint32_t handler, std::string_view name) {
    const auto mdhd = b.begin_full(kBoxMdhd, 0, 0);
    b.u32(0);
    b.u32(0);
    b.u32(static_cast<std::uint32_t>(kVideoTimescale));
    b.u32(0);
    b.u16(kLanguageUndetermined);
    b.u16(0);
    b.end(mdhd);
    const auto hdlr = b.begin_full(kBoxHdlr, 0, 0);
    b.u32(0);  // pre_defined
    b.u32(handler);
    b.zeros(12);
    b.text(name);
    b.u8(0);
    b.end(hdlr);
}

void write_dinf(BoxBuilder& b) {
    const auto dinf = b.begin(kBoxDinf);
    const auto dref = b.begin_full(kBoxDref, 0, 0);
    b.u32(1);
    // flags 1: データは同じファイルの中にある。
    const auto url = b.begin_full(kBoxUrl, 0, 0x000001);
    b.end(url);
    b.end(dref);
    b.end(dinf);
}

// サンプルを持たない表（stts、stsc、stsz、stco）。
void write_empty_tables(BoxBuilder& b) {
    for (const auto type : {kBoxStts, kBoxStsc}) {
        const auto box = b.begin_full(type, 0, 0);
        b.u32(0);
        b.end(box);
    }
    const auto stsz = b.begin_full(kBoxStsz, 0, 0);
    b.u32(0);
    b.u32(0);
    b.end(stsz);
    const auto stco = b.begin_full(kBoxStco, 0, 0);
    b.u32(0);
    b.end(stco);
}

void write_avc1(BoxBuilder& b, const Fmp4VideoTrack& video) {
    const auto& sps = video.parameter_sets.sps;
    const auto& pps = video.parameter_sets.pps;
    const auto avc1 = b.begin(kBoxAvc1);
    b.zeros(6);
    b.u16(1);  // data_reference_index
    b.zeros(2 + 2 + 12);
    b.u16(static_cast<std::uint16_t>(video.size.width));
    b.u16(static_cast<std::uint16_t>(video.size.height));
    b.u32(kResolution72Dpi);
    b.u32(kResolution72Dpi);
    b.u32(0);
    b.u16(1);     // frame_count
    b.zeros(32);  // compressorname
    b.u16(kVideoDepth);
    b.u16(kPreDefinedMinusOne);
    const auto avcc = b.begin(kBoxAvcC);
    b.u8(kAvcConfigurationVersion);
    // SPS の 2 から 4 バイト目: profile_idc、constraint_set のフラグ、level_idc。
    b.u8(sps[1]);
    b.u8(sps[2]);
    b.u8(sps[3]);
    b.u8(kAvcLengthSizeMinusOne);
    b.u8(kAvcOneSps);
    b.u16(static_cast<std::uint16_t>(sps.size()));
    b.bytes(sps);
    b.u8(kAvcOnePps);
    b.u16(static_cast<std::uint16_t>(pps.size()));
    b.bytes(pps);
    for (const auto profile : kHighProfiles) {
        if (sps[1] == profile) {
            b.u8(kAvcChroma420);
            b.u8(kAvcBitDepth8);
            b.u8(kAvcBitDepth8);
            b.u8(kAvcNoSpsExt);
            break;
        }
    }
    b.end(avcc);
    b.end(avc1);
}

// 記述子（タグと 1 バイトの長さ）。ここで書く記述子はどれも 127 バイトより短い。
void descriptor_header(BoxBuilder& b, std::uint8_t tag, std::size_t length) {
    assert(length < 0x80);
    b.u8(tag);
    b.u8(static_cast<std::uint8_t>(length));
}

void write_mp4a(BoxBuilder& b, const Fmp4AudioTrack& audio) {
    const auto mp4a = b.begin(kBoxMp4a);
    b.zeros(6);
    b.u16(1);  // data_reference_index
    b.zeros(8);
    b.u16(kAudioChannels);
    b.u16(kAudioSampleSize);
    b.u16(0);
    b.u16(0);
    b.u32(static_cast<std::uint32_t>(kVideoTimescale) << 16);
    const auto esds = b.begin_full(kBoxEsds, 0, 0);
    // 記述子の中身の長さ。DecoderConfigDescriptor は固定の 13 バイトと DecoderSpecificInfo
    // （頭の 2 バイトと AudioSpecificConfig）、ES_Descriptor は固定の 3 バイトと 2 つの記述子。
    constexpr std::size_t kSpecificInfo = 2 + kAacLcStereo48kConfig.size();
    constexpr std::size_t kDecoderConfig = 13 + kSpecificInfo;
    constexpr std::size_t kSlConfig = 2 + 1;
    descriptor_header(b, kTagEsDescriptor, 3 + 2 + kDecoderConfig + kSlConfig);
    b.u16(0);  // ES_ID
    b.u8(0);   // フラグ（依存も URL もない）
    descriptor_header(b, kTagDecoderConfig, kDecoderConfig);
    b.u8(kObjectTypeMpeg4Audio);
    b.u8(kStreamTypeAudio);
    b.u24(0);  // bufferSizeDB
    b.u32(audio.bitrate);
    b.u32(audio.bitrate);
    descriptor_header(b, kTagDecoderSpecificInfo, kAacLcStereo48kConfig.size());
    b.bytes(kAacLcStereo48kConfig);
    descriptor_header(b, kTagSlConfig, 1);
    b.u8(kSlPredefinedMp4);
    b.end(esds);
    b.end(mp4a);
}

void write_video_trak(BoxBuilder& b, const Fmp4VideoTrack& video) {
    const auto trak = b.begin(kBoxTrak);
    write_tkhd(b, kVideoTrackId, false, video.size);
    const auto mdia = b.begin(kBoxMdia);
    write_mdhd_hdlr(b, kHandlerVideo, kVideoHandlerName);
    const auto minf = b.begin(kBoxMinf);
    const auto vmhd = b.begin_full(kBoxVmhd, 0, 0x000001);
    b.zeros(2 + 6);
    b.end(vmhd);
    write_dinf(b);
    const auto stbl = b.begin(kBoxStbl);
    const auto stsd = b.begin_full(kBoxStsd, 0, 0);
    b.u32(1);
    write_avc1(b, video);
    b.end(stsd);
    write_empty_tables(b);
    b.end(stbl);
    b.end(minf);
    b.end(mdia);
    b.end(trak);
}

void write_audio_trak(BoxBuilder& b, const Fmp4AudioTrack& audio) {
    const auto trak = b.begin(kBoxTrak);
    write_tkhd(b, kAudioTrackId, true, Size{0, 0});
    if (audio.priming > 0) {
        write_edts(b, audio.priming);
    }
    const auto mdia = b.begin(kBoxMdia);
    write_mdhd_hdlr(b, kHandlerSound, kSoundHandlerName);
    const auto minf = b.begin(kBoxMinf);
    const auto smhd = b.begin_full(kBoxSmhd, 0, 0);
    b.u16(0);
    b.u16(0);
    b.end(smhd);
    write_dinf(b);
    const auto stbl = b.begin(kBoxStbl);
    const auto stsd = b.begin_full(kBoxStsd, 0, 0);
    b.u32(1);
    write_mp4a(b, audio);
    b.end(stsd);
    write_empty_tables(b);
    b.end(stbl);
    b.end(minf);
    b.end(mdia);
    b.end(trak);
}

void write_trex(BoxBuilder& b, std::uint32_t track_id) {
    const auto trex = b.begin_full(kBoxTrex, 0, 0);
    b.u32(track_id);
    b.u32(1);  // default_sample_description_index
    b.u32(0);  // default_sample_duration
    b.u32(0);  // default_sample_size
    b.u32(0);  // default_sample_flags
    b.end(trex);
}

// traf を書き、trun の data_offset の欄の位置を返す（mdat の位置が決まってから埋める）。
std::size_t write_traf(BoxBuilder& b, std::uint32_t track_id, const Fmp4Run& run, bool video) {
    const auto traf = b.begin(kBoxTraf);
    const auto tfhd = b.begin_full(kBoxTfhd, 0, kTfhdDefaultBaseIsMoof);
    b.u32(track_id);
    b.end(tfhd);
    const auto tfdt = b.begin_full(kBoxTfdt, 1, 0);
    b.u64(run.base_decode_time);
    b.end(tfdt);
    const std::uint32_t flags =
        kTrunDataOffset | kTrunSampleDuration | kTrunSampleSize | (video ? kTrunSampleFlags : 0);
    const auto trun = b.begin_full(kBoxTrun, 0, flags);
    b.u32(static_cast<std::uint32_t>(run.samples.size()));
    const std::size_t data_offset_at = b.size();
    b.u32(0);
    for (const auto& sample : run.samples) {
        b.u32(sample.duration);
        b.u32(static_cast<std::uint32_t>(sample.data.size()));
        if (video) {
            b.u32(sample.sync ? kSampleFlagsSync : kSampleFlagsNonSync);
        }
    }
    b.end(trun);
    b.end(traf);
    return data_offset_at;
}

std::size_t payload_bytes(std::span<const Fmp4Sample> samples) noexcept {
    std::size_t total = 0;
    for (const auto& sample : samples) {
        total += sample.data.size();
    }
    return total;
}

}  // namespace

Fmp4Writer::Fmp4Writer(Fmp4VideoTrack video, Fmp4AudioTrack audio)
    : video_(std::move(video)), audio_(audio) {}

std::vector<std::uint8_t> Fmp4Writer::init_segment() {
    BoxBuilder b;
    write_ftyp(b);
    const auto moov = b.begin(kBoxMoov);
    write_mvhd(b);
    write_video_trak(b, video_);
    write_audio_trak(b, audio_);
    const auto mvex = b.begin(kBoxMvex);
    write_trex(b, kVideoTrackId);
    write_trex(b, kAudioTrackId);
    b.end(mvex);
    b.end(moov);
    offset_ += b.size();
    return b.take();
}

std::vector<std::uint8_t> Fmp4Writer::fragment(const Fmp4Run& video, const Fmp4Run& audio) {
    assert(!video.samples.empty());
    random_access_.push_back(RandomAccessEntry{video.base_decode_time, offset_});
    BoxBuilder b;
    const auto moof = b.begin(kBoxMoof);
    const auto mfhd = b.begin_full(kBoxMfhd, 0, 0);
    b.u32(++sequence_);
    b.end(mfhd);
    const auto video_offset_at = write_traf(b, kVideoTrackId, video, true);
    std::optional<std::size_t> audio_offset_at;
    if (!audio.samples.empty()) {
        audio_offset_at = write_traf(b, kAudioTrackId, audio, false);
    }
    b.end(moof);
    // default-base-is-moof なので、データの位置は moof の先頭からの距離。
    const auto moof_size = static_cast<std::uint32_t>(b.size());
    const auto video_bytes = payload_bytes(video.samples);
    b.patch_u32(video_offset_at, moof_size + kBoxHeaderBytes);
    if (audio_offset_at) {
        b.patch_u32(*audio_offset_at,
                    moof_size + kBoxHeaderBytes + static_cast<std::uint32_t>(video_bytes));
    }
    const auto mdat = b.begin(kBoxMdat);
    for (const auto& sample : video.samples) {
        b.bytes(sample.data);
    }
    for (const auto& sample : audio.samples) {
        b.bytes(sample.data);
    }
    b.end(mdat);
    offset_ += b.size();
    return b.take();
}

std::vector<std::uint8_t> Fmp4Writer::finish() {
    BoxBuilder b;
    const auto mfra = b.begin(kBoxMfra);
    // version 1: 時刻と位置を 64 ビットで書く。traf、trun、サンプルの番号はどれも 1 バイト。
    const auto tfra = b.begin_full(kBoxTfra, 1, 0);
    b.u32(kVideoTrackId);
    b.u32(0);
    b.u32(static_cast<std::uint32_t>(random_access_.size()));
    for (const auto& entry : random_access_) {
        b.u64(entry.time);
        b.u64(entry.moof_offset);
        b.u8(1);
        b.u8(1);
        b.u8(1);
    }
    b.end(tfra);
    const auto mfro = b.begin_full(kBoxMfro, 0, 0);
    const std::size_t mfra_size_at = b.size();
    b.u32(0);
    b.end(mfro);
    b.end(mfra);
    // mfro は mfra 全体の大きさを持ち、ファイルの末尾から mfra を見つけられるようにする。
    b.patch_u32(mfra_size_at, static_cast<std::uint32_t>(b.size()));
    offset_ += b.size();
    return b.take();
}

}  // namespace vocroz::video::wire
