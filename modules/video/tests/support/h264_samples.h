// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のテストで使う、H.264 の Annex B の形をしたフレーム。中身は復号できる映像ではなく、
// NAL ユニットの種類と区切りだけを本物と同じにしたもの。
#pragma once

#include <cstdint>
#include <vector>

#include "vocroz/video/ports/video_encoder.h"

namespace vocroz::video::test {

/// SPS（High プロファイル 100、レベル 4.0）。
inline const std::vector<std::uint8_t> kTestSps{0x67, 0x64, 0x00, 0x28, 0xAC, 0xD9, 0x40};
/// PPS。
inline const std::vector<std::uint8_t> kTestPps{0x68, 0xEE, 0x3C, 0x80};

/// IDR フレーム（区切り、SPS、PPS、IDR のスライス）。serial はスライスの中身に入れる印。
inline std::vector<std::uint8_t> idr_annexb(std::uint8_t serial) {
    std::vector<std::uint8_t> out{0x00, 0x00, 0x00, 0x01, 0x09, 0xF0};
    out.insert(out.end(), {0x00, 0x00, 0x00, 0x01});
    out.insert(out.end(), kTestSps.begin(), kTestSps.end());
    out.insert(out.end(), {0x00, 0x00, 0x01});
    out.insert(out.end(), kTestPps.begin(), kTestPps.end());
    out.insert(out.end(), {0x00, 0x00, 0x00, 0x01, 0x65, 0x88, serial, 0x10});
    return out;
}

/// IDR でないフレーム（P のスライス 1 つ）。
inline std::vector<std::uint8_t> p_annexb(std::uint8_t serial) {
    return {0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, serial};
}

/// 圧縮した映像のフレーム。
inline EncodedVideoFrame video_frame(std::int64_t timestamp, bool idr, std::uint8_t serial = 1) {
    return EncodedVideoFrame{idr ? idr_annexb(serial) : p_annexb(serial), timestamp, idr};
}

}  // namespace vocroz::video::test
