// SPDX-License-Identifier: AGPL-3.0-only
//
// fmp4_reader.h の実装（信頼境界のパーサー）。
//
// ファイルの最上位のボックスを先頭から順にたどる。
//   ftyp → （free）→ moov → { moof → mdat | free | mfra }...
// moov と moof は丸ごと読んで中身を確かめ、mdat は頭だけを読む（サンプルの中身は読まない）。
// フラグメントは、moof が形式どおりで、その次に mdat があり、moof が指すすべてのサンプルが
// その mdat の中にあるときだけ完全とみなす。異常終了で途中まで書かれた moof や mdat、
// 想定しない種類のボックスに出会ったら、そこで止め、その手前までを再生できる部分とする。

#include "vocroz/video/fmp4_reader.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <utility>

#include "wire/fmp4_boxes.h"

namespace vocroz::video {
namespace {

using common::make_unexpected;
using namespace vocroz::video::wire;

// moov の大きさの上限。2 本のトラックの頭と SPS、PPS だけなので数 KiB に収まる。
constexpr std::uint64_t kMaxMoovBytes = std::uint64_t{1} << 20;
// moof の大きさの上限。1 秒のフラグメントは 60 fps でも数 KiB で、ほかのソフトが長い
// フラグメントを書いたファイルを読むときの余裕を見る。
constexpr std::uint64_t kMaxMoofBytes = std::uint64_t{4} << 20;
// 読み取るサンプルの総数の上限（60 fps の映像と AAC の音声を合わせて 10 時間分より多い）。
// 壊れたファイルの大きな sample_count でメモリを使い切らないため。
constexpr std::size_t kMaxTimelineSamples = std::size_t{8'000'000};
// トラックと、1 つの moof の traf の数の上限。
constexpr std::size_t kMaxTracks = 16;
// tfhd の任意の欄の印（ISO/IEC 14496-12 の 8.8.7）。
constexpr std::uint32_t kTfhdBaseDataOffset = 0x000001;
constexpr std::uint32_t kTfhdSampleDescriptionIndex = 0x000002;
constexpr std::uint32_t kTfhdDefaultDuration = 0x000008;
constexpr std::uint32_t kTfhdDefaultSize = 0x000010;
constexpr std::uint32_t kTfhdDefaultFlags = 0x000020;

// ビッグエンディアンの値を範囲を確かめながら読む。範囲を外れたら ok() が false になり、以後は
// 0 を返す。
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::uint8_t u8() {
        if (!need(1)) {
            return 0;
        }
        return bytes_[pos_++];
    }
    std::uint16_t u16() {
        const auto hi = u8();
        return static_cast<std::uint16_t>((hi << 8) | u8());
    }
    std::uint32_t u24() {
        const std::uint32_t hi = u8();
        return (hi << 16) | u16();
    }
    std::uint32_t u32() {
        const std::uint32_t hi = u16();
        return (hi << 16) | u16();
    }
    std::uint64_t u64() {
        const std::uint64_t hi = u32();
        return (hi << 32) | u32();
    }
    void skip(std::size_t count) {
        if (need(count)) {
            pos_ += count;
        }
    }
    [[nodiscard]] bool ok() const noexcept {
        return ok_;
    }
    [[nodiscard]] std::size_t remaining() const noexcept {
        return ok_ ? bytes_.size() - pos_ : 0;
    }

private:
    bool need(std::size_t count) {
        if (!ok_ || bytes_.size() - pos_ < count) {
            ok_ = false;
            return false;
        }
        return true;
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

// 子のボックス 1 つ。
struct ChildBox {
    std::uint32_t type = 0;
    // 頭を除いた中身。
    std::span<const std::uint8_t> payload;
};

// bytes の中に並ぶボックスを子として分ける。長さが合わなければ std::nullopt。
std::optional<std::vector<ChildBox>> children_of(std::span<const std::uint8_t> bytes) {
    std::vector<ChildBox> children;
    std::size_t pos = 0;
    while (pos < bytes.size()) {
        ByteReader r(bytes.subspan(pos));
        std::uint64_t size = r.u32();
        const std::uint32_t type = r.u32();
        std::uint64_t header = kBoxHeaderBytes;
        if (size == 1) {
            size = r.u64();
            header = kLargeBoxHeaderBytes;
        }
        if (!r.ok() || size < header || size > bytes.size() - pos) {
            return std::nullopt;
        }
        const auto length = static_cast<std::size_t>(size);
        children.push_back(ChildBox{type, bytes.subspan(pos + header, length - header)});
        pos += length;
    }
    return children;
}

const ChildBox* find_child(const std::vector<ChildBox>& children, std::uint32_t type) {
    const auto it = std::find_if(children.begin(), children.end(),
                                 [type](const ChildBox& c) { return c.type == type; });
    return it == children.end() ? nullptr : &*it;
}

// トラックの既定値（trex）。
struct TrackDefaults {
    std::uint32_t duration = 0;
    std::uint32_t size = 0;
    std::uint32_t flags = 0;
};

// moov から読んだ値。
struct MovieInfo {
    std::vector<Fmp4TrackTimeline> tracks;
    std::map<std::uint32_t, TrackDefaults> defaults;
};

// trak 1 つを読む。
std::optional<Fmp4TrackTimeline> parse_trak(std::span<const std::uint8_t> payload) {
    const auto trak = children_of(payload);
    if (!trak) {
        return std::nullopt;
    }
    const auto* tkhd = find_child(*trak, kBoxTkhd);
    const auto* mdia_box = find_child(*trak, kBoxMdia);
    if (tkhd == nullptr || mdia_box == nullptr) {
        return std::nullopt;
    }
    Fmp4TrackTimeline track;
    ByteReader th(tkhd->payload);
    const auto th_version = th.u8();
    th.skip(3);
    th.skip(th_version == 1 ? 16 : 8);  // creation_time, modification_time
    track.track_id = th.u32();
    const auto mdia = children_of(mdia_box->payload);
    if (!th.ok() || !mdia) {
        return std::nullopt;
    }
    const auto* mdhd = find_child(*mdia, kBoxMdhd);
    const auto* hdlr = find_child(*mdia, kBoxHdlr);
    if (mdhd == nullptr || hdlr == nullptr) {
        return std::nullopt;
    }
    ByteReader mh(mdhd->payload);
    const auto mh_version = mh.u8();
    mh.skip(3);
    mh.skip(mh_version == 1 ? 16 : 8);
    track.timescale = mh.u32();
    ByteReader hr(hdlr->payload);
    hr.skip(4 + 4);  // version と flags、pre_defined
    track.handler = hr.u32();
    if (!mh.ok() || !hr.ok() || track.timescale == 0) {
        return std::nullopt;
    }
    if (const auto* edts = find_child(*trak, kBoxEdts)) {
        const auto edits = children_of(edts->payload);
        const auto* elst = edits ? find_child(*edits, kBoxElst) : nullptr;
        if (elst == nullptr) {
            return std::nullopt;
        }
        ByteReader er(elst->payload);
        const auto version = er.u8();
        er.skip(3);
        const auto count = er.u32();
        // 最初の空でない編集（media_time が -1 でないもの）の始まりを使う。
        for (std::uint32_t i = 0; i < count && er.ok(); ++i) {
            std::int64_t media_time = 0;
            if (version == 1) {
                er.skip(8);
                media_time = static_cast<std::int64_t>(er.u64());
            } else {
                er.skip(4);
                media_time = static_cast<std::int32_t>(er.u32());
            }
            er.skip(4);
            if (media_time >= 0) {
                track.media_start = media_time;
                break;
            }
        }
        if (!er.ok()) {
            return std::nullopt;
        }
    }
    return track;
}

// moov を読む。トラックと、mvex の既定値がそろっていなければ std::nullopt。
std::optional<MovieInfo> parse_moov(std::span<const std::uint8_t> payload) {
    const auto moov = children_of(payload);
    if (!moov) {
        return std::nullopt;
    }
    MovieInfo info;
    const ChildBox* mvex = nullptr;
    for (const auto& child : *moov) {
        if (child.type == kBoxTrak) {
            auto track = parse_trak(child.payload);
            if (!track || info.tracks.size() >= kMaxTracks) {
                return std::nullopt;
            }
            info.tracks.push_back(std::move(*track));
        } else if (child.type == kBoxMvex) {
            mvex = &child;
        }
    }
    if (info.tracks.empty() || mvex == nullptr) {
        return std::nullopt;
    }
    const auto extends = children_of(mvex->payload);
    if (!extends) {
        return std::nullopt;
    }
    for (const auto& child : *extends) {
        if (child.type != kBoxTrex) {
            continue;
        }
        ByteReader r(child.payload);
        r.skip(4);
        const auto track_id = r.u32();
        r.skip(4);
        TrackDefaults defaults;
        defaults.duration = r.u32();
        defaults.size = r.u32();
        defaults.flags = r.u32();
        if (!r.ok()) {
            return std::nullopt;
        }
        info.defaults[track_id] = defaults;
    }
    return info;
}

// moof の中の、トラック 1 本分のサンプル。
struct FragmentRun {
    std::uint32_t track_id = 0;
    std::optional<std::uint64_t> base_decode_time;
    std::vector<Fmp4SampleInfo> samples;
    // サンプルのデータの位置（ファイルの先頭から）と長さの範囲。
    std::uint64_t data_begin = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t data_end = 0;
};

// trun 1 つを読み、run に足す。data_cursor はこの trun のデータの始まり（data_offset がなければ
// 前の trun の続き）で、読んだ後は次の trun の始まりにする。
bool parse_trun(std::span<const std::uint8_t> payload, std::uint64_t base,
                const TrackDefaults& defaults, std::uint64_t& data_cursor, FragmentRun& run,
                std::size_t sample_budget) {
    ByteReader r(payload);
    r.skip(1);
    const auto flags = r.u24();
    const auto count = r.u32();
    if (flags & kTrunDataOffset) {
        const auto offset = static_cast<std::int32_t>(r.u32());
        if (offset < 0) {
            return false;
        }
        data_cursor = base + static_cast<std::uint64_t>(offset);
    }
    std::optional<std::uint32_t> first_flags;
    if (flags & kTrunFirstSampleFlags) {
        first_flags = r.u32();
    }
    // 1 サンプルあたりの欄の長さ。sample_count が中身の長さに収まるかを先に確かめ、
    // 壊れた大きな値で確保しない。
    std::size_t per_sample = 0;
    for (const auto bit :
         {kTrunSampleDuration, kTrunSampleSize, kTrunSampleFlags, kTrunSampleCompositionOffset}) {
        per_sample += (flags & bit) ? 4 : 0;
    }
    if (!r.ok() || count > sample_budget ||
        (per_sample > 0 && count > r.remaining() / per_sample)) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        Fmp4SampleInfo sample;
        sample.duration = (flags & kTrunSampleDuration) ? r.u32() : defaults.duration;
        sample.size = (flags & kTrunSampleSize) ? r.u32() : defaults.size;
        std::uint32_t sample_flags = defaults.flags;
        if (flags & kTrunSampleFlags) {
            sample_flags = r.u32();
        } else if (i == 0 && first_flags) {
            sample_flags = *first_flags;
        }
        if (flags & kTrunSampleCompositionOffset) {
            r.skip(4);
        }
        sample.sync = (sample_flags & kSampleFlagNonSyncBit) == 0;
        if (data_cursor > std::numeric_limits<std::uint64_t>::max() - sample.size) {
            return false;
        }
        sample.offset = data_cursor;
        run.data_begin = std::min(run.data_begin, data_cursor);
        data_cursor += sample.size;
        run.data_end = std::max(run.data_end, data_cursor);
        run.samples.push_back(sample);
    }
    return r.ok();
}

// moof を読む。moof_offset はファイルの中の moof の位置。
std::optional<std::vector<FragmentRun>> parse_moof(std::span<const std::uint8_t> payload,
                                                   std::uint64_t moof_offset,
                                                   const MovieInfo& movie,
                                                   std::size_t sample_budget) {
    const auto moof = children_of(payload);
    if (!moof || find_child(*moof, kBoxMfhd) == nullptr) {
        return std::nullopt;
    }
    std::vector<FragmentRun> runs;
    for (const auto& child : *moof) {
        if (child.type != kBoxTraf) {
            continue;
        }
        const auto traf = children_of(child.payload);
        const auto* tfhd = traf ? find_child(*traf, kBoxTfhd) : nullptr;
        if (tfhd == nullptr || runs.size() >= kMaxTracks) {
            return std::nullopt;
        }
        ByteReader h(tfhd->payload);
        h.skip(1);
        const auto flags = h.u24();
        FragmentRun run;
        run.track_id = h.u32();
        const auto known = movie.defaults.find(run.track_id);
        if (known == movie.defaults.end()) {
            return std::nullopt;
        }
        TrackDefaults defaults = known->second;
        // 既定の基準はこのフラグメントの moof の先頭（default-base-is-moof と同じ扱い）。
        std::uint64_t base = moof_offset;
        if (flags & kTfhdBaseDataOffset) {
            base = h.u64();
        }
        if (flags & kTfhdSampleDescriptionIndex) {
            h.skip(4);
        }
        if (flags & kTfhdDefaultDuration) {
            defaults.duration = h.u32();
        }
        if (flags & kTfhdDefaultSize) {
            defaults.size = h.u32();
        }
        if (flags & kTfhdDefaultFlags) {
            defaults.flags = h.u32();
        }
        if (!h.ok()) {
            return std::nullopt;
        }
        std::uint64_t cursor = base;
        for (const auto& box : *traf) {
            if (box.type == kBoxTfdt) {
                ByteReader t(box.payload);
                const auto version = t.u8();
                t.skip(3);
                run.base_decode_time = version == 1 ? t.u64() : t.u32();
                if (!t.ok()) {
                    return std::nullopt;
                }
            } else if (box.type == kBoxTrun) {
                if (!parse_trun(box.payload, base, defaults, cursor, run,
                                sample_budget - std::min(sample_budget, run.samples.size()))) {
                    return std::nullopt;
                }
            }
        }
        runs.push_back(std::move(run));
    }
    return runs;
}

// ファイルの最上位のボックスの頭。
struct TopBox {
    std::uint32_t type = 0;
    std::uint64_t offset = 0;
    std::uint64_t header = 0;
    std::uint64_t size = 0;

    [[nodiscard]] std::uint64_t end() const noexcept {
        return offset + size;
    }
};

// offset の最上位のボックスの頭を読む。頭が書けていないか、長さがファイルに収まらなければ
// std::nullopt（書きかけ）。
common::Result<std::optional<TopBox>, Fmp4ReadError> read_top_box(std::uint64_t file_size,
                                                                  const Fmp4ReadAt& read_at,
                                                                  std::uint64_t offset) {
    if (file_size - offset < kBoxHeaderBytes) {
        return std::optional<TopBox>{};
    }
    std::array<std::uint8_t, kLargeBoxHeaderBytes> buffer{};
    if (!read_at(offset, std::span(buffer).first(kBoxHeaderBytes))) {
        return make_unexpected(Fmp4ReadError::kReadFailed);
    }
    ByteReader r(buffer);
    TopBox box;
    box.offset = offset;
    box.size = r.u32();
    box.type = r.u32();
    box.header = kBoxHeaderBytes;
    if (box.size == 1) {
        if (file_size - offset < kLargeBoxHeaderBytes) {
            return std::optional<TopBox>{};
        }
        if (!read_at(offset + kBoxHeaderBytes, std::span(buffer).subspan(kBoxHeaderBytes))) {
            return make_unexpected(Fmp4ReadError::kReadFailed);
        }
        box.size = r.u64();
        box.header = kLargeBoxHeaderBytes;
    }
    // 大きさ 0（ファイルの終わりまで）は録画では書かないので、書きかけとして扱う。
    if (box.size < box.header || box.size > file_size - offset) {
        return std::optional<TopBox>{};
    }
    return std::optional<TopBox>{box};
}

common::Result<std::vector<std::uint8_t>, Fmp4ReadError> read_payload(const Fmp4ReadAt& read_at,
                                                                      const TopBox& box) {
    std::vector<std::uint8_t> payload(static_cast<std::size_t>(box.size - box.header));
    if (!read_at(box.offset + box.header, payload)) {
        return make_unexpected(Fmp4ReadError::kReadFailed);
    }
    return payload;
}

// ファイルをたどる。timeline が nullptr でなければ、完全なフラグメントのサンプルを足す。
common::Result<Fmp4Layout, Fmp4ReadError> walk(std::uint64_t file_size, const Fmp4ReadAt& read_at,
                                               Fmp4Timeline* timeline) {
    auto first = read_top_box(file_size, read_at, 0);
    if (!first) {
        return make_unexpected(first.error());
    }
    if (!first.value() || first.value()->type != kBoxFtyp) {
        return make_unexpected(Fmp4ReadError::kNoInitSegment);
    }
    std::uint64_t pos = first.value()->end();
    // ftyp と moov の間の free を飛ばす。
    std::optional<TopBox> moov_box;
    while (true) {
        auto box = read_top_box(file_size, read_at, pos);
        if (!box) {
            return make_unexpected(box.error());
        }
        if (!box.value() || (box.value()->type != kBoxFree && box.value()->type != kBoxMoov)) {
            return make_unexpected(Fmp4ReadError::kNoInitSegment);
        }
        pos = box.value()->end();
        if (box.value()->type == kBoxMoov) {
            moov_box = box.value();
            break;
        }
    }
    if (moov_box->size > kMaxMoovBytes) {
        return make_unexpected(Fmp4ReadError::kTooLarge);
    }
    const auto moov_payload = read_payload(read_at, *moov_box);
    if (!moov_payload) {
        return make_unexpected(moov_payload.error());
    }
    auto movie = parse_moov(moov_payload.value());
    if (!movie) {
        return make_unexpected(Fmp4ReadError::kMalformed);
    }
    // トラックごとの、次のサンプルのデコードの時刻（tfdt がないフラグメントで使う）。
    std::map<std::uint32_t, std::uint64_t> next_decode_time;
    std::size_t total_samples = 0;
    if (timeline != nullptr) {
        timeline->tracks = movie->tracks;
    }

    Fmp4Layout layout;
    layout.complete_bytes = pos;
    while (pos < file_size && !layout.finished) {
        auto box = read_top_box(file_size, read_at, pos);
        if (!box) {
            return make_unexpected(box.error());
        }
        if (!box.value()) {
            break;
        }
        const TopBox current = *box.value();
        if (current.type == kBoxFree) {
            pos = current.end();
            layout.complete_bytes = pos;
            continue;
        }
        if (current.type == kBoxMfra) {
            pos = current.end();
            layout.complete_bytes = pos;
            layout.finished = true;
            continue;
        }
        if (current.type != kBoxMoof || current.size > kMaxMoofBytes) {
            break;
        }
        auto mdat = read_top_box(file_size, read_at, current.end());
        if (!mdat) {
            return make_unexpected(mdat.error());
        }
        if (!mdat.value() || mdat.value()->type != kBoxMdat) {
            break;
        }
        const auto moof_payload = read_payload(read_at, current);
        if (!moof_payload) {
            return make_unexpected(moof_payload.error());
        }
        auto runs = parse_moof(moof_payload.value(), current.offset, *movie,
                               kMaxTimelineSamples - total_samples);
        const std::uint64_t data_begin = mdat.value()->offset + mdat.value()->header;
        const std::uint64_t data_end = mdat.value()->end();
        const bool inside = runs && std::all_of(runs->begin(), runs->end(), [&](const auto& run) {
                                return run.samples.empty() ||
                                       (run.data_begin >= data_begin && run.data_end <= data_end);
                            });
        if (!inside) {
            break;
        }
        for (auto& run : *runs) {
            total_samples += run.samples.size();
            auto& next = next_decode_time[run.track_id];
            std::uint64_t time = run.base_decode_time.value_or(next);
            for (auto& sample : run.samples) {
                sample.decode_time = time;
                time += sample.duration;
            }
            next = time;
            if (timeline == nullptr) {
                continue;
            }
            for (auto& track : timeline->tracks) {
                if (track.track_id == run.track_id) {
                    track.samples.insert(track.samples.end(), run.samples.begin(),
                                         run.samples.end());
                    break;
                }
            }
        }
        ++layout.fragments;
        pos = data_end;
        layout.complete_bytes = pos;
    }
    return layout;
}

}  // namespace

const Fmp4TrackTimeline* Fmp4Timeline::find(std::uint32_t handler) const noexcept {
    const auto it = std::find_if(tracks.begin(), tracks.end(),
                                 [handler](const auto& t) { return t.handler == handler; });
    return it == tracks.end() ? nullptr : &*it;
}

common::Result<Fmp4Layout, Fmp4ReadError> scan_fmp4(std::uint64_t file_size,
                                                    const Fmp4ReadAt& read_at) {
    return walk(file_size, read_at, nullptr);
}

common::Result<Fmp4Timeline, Fmp4ReadError> read_fmp4_timeline(std::uint64_t file_size,
                                                               const Fmp4ReadAt& read_at) {
    Fmp4Timeline timeline;
    const auto layout = walk(file_size, read_at, &timeline);
    if (!layout) {
        return make_unexpected(layout.error());
    }
    return timeline;
}

Fmp4ReadAt make_memory_read_at(std::span<const std::uint8_t> bytes) {
    return [bytes](std::uint64_t offset, std::span<std::uint8_t> out) {
        if (offset > bytes.size() || out.size() > bytes.size() - offset) {
            return false;
        }
        // 中身のないボックスでは 0 バイトを読む。空の span のポインターは null のことがあり、
        // memcpy に null を渡すのは 0 バイトでも未定義の動作になるので、写さずに返す。
        if (out.empty()) {
            return true;
        }
        std::memcpy(out.data(), bytes.data() + offset, out.size());
        return true;
    };
}

}  // namespace vocroz::video
