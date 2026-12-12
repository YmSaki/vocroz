// SPDX-License-Identifier: AGPL-3.0-only
//
// h264_nal_utils.h の実装。

#include "detail/h264_nal_utils.h"

#include <cstddef>

namespace vocroz::video::detail {
namespace {

// nal_unit_type は NAL ヘッダーの下位 5 ビット。
constexpr std::uint8_t kNalTypeMask = 0x1F;
// SPS のうち、avcC に写すプロファイル、互換性の印、レベルまでの長さ（NAL ヘッダーを含む）。
constexpr std::size_t kMinSpsBytes = 4;
// サンプルの中の NAL ユニットの長さの欄の大きさ（avcC の lengthSizeMinusOne = 3）。
constexpr std::size_t kLengthFieldBytes = 4;

// pos から始まる開始コードの長さ（3 か 4）。開始コードでなければ 0。
std::size_t start_code_at(std::span<const std::uint8_t> bytes, std::size_t pos) noexcept {
    if (pos + 3 <= bytes.size() && bytes[pos] == 0 && bytes[pos + 1] == 0 && bytes[pos + 2] == 1) {
        return 3;
    }
    if (pos + 4 <= bytes.size() && bytes[pos] == 0 && bytes[pos + 1] == 0 && bytes[pos + 2] == 0 &&
        bytes[pos + 3] == 1) {
        return 4;
    }
    return 0;
}

}  // namespace

std::vector<std::span<const std::uint8_t>> split_annexb(std::span<const std::uint8_t> annexb) {
    std::vector<std::span<const std::uint8_t>> nals;
    std::size_t pos = 0;
    // 最初の開始コードを探す。
    while (pos < annexb.size() && start_code_at(annexb, pos) == 0) {
        ++pos;
    }
    while (pos < annexb.size()) {
        const std::size_t begin = pos + start_code_at(annexb, pos);
        std::size_t end = begin;
        while (end < annexb.size() && start_code_at(annexb, end) == 0) {
            ++end;
        }
        // 次の開始コードの前の 0（trailing_zero_8bits）は NAL ユニットに含めない。
        std::size_t last = end;
        while (last > begin && annexb[last - 1] == 0) {
            --last;
        }
        if (last > begin) {
            nals.push_back(annexb.subspan(begin, last - begin));
        }
        pos = end;
    }
    return nals;
}

std::uint8_t nal_type(std::span<const std::uint8_t> nal) noexcept {
    return static_cast<std::uint8_t>(nal.front() & kNalTypeMask);
}

std::vector<std::uint8_t> annexb_to_sample(std::span<const std::uint8_t> annexb) {
    std::vector<std::uint8_t> sample;
    sample.reserve(annexb.size());
    for (const auto nal : split_annexb(annexb)) {
        const auto type = nal_type(nal);
        if (type == kNalTypeSps || type == kNalTypePps || type == kNalTypeAccessUnitDelimiter) {
            continue;
        }
        const auto size = static_cast<std::uint32_t>(nal.size());
        for (std::size_t i = 0; i < kLengthFieldBytes; ++i) {
            const auto shift = 8 * (kLengthFieldBytes - 1 - i);
            sample.push_back(static_cast<std::uint8_t>((size >> shift) & 0xFF));
        }
        sample.insert(sample.end(), nal.begin(), nal.end());
    }
    return sample;
}

std::optional<ParameterSets> find_parameter_sets(std::span<const std::uint8_t> annexb) {
    ParameterSets sets;
    for (const auto nal : split_annexb(annexb)) {
        const auto type = nal_type(nal);
        if (type == kNalTypeSps && sets.sps.empty() && nal.size() >= kMinSpsBytes) {
            sets.sps.assign(nal.begin(), nal.end());
        } else if (type == kNalTypePps && sets.pps.empty()) {
            sets.pps.assign(nal.begin(), nal.end());
        }
    }
    if (sets.sps.empty() || sets.pps.empty()) {
        return std::nullopt;
    }
    return sets;
}

}  // namespace vocroz::video::detail
