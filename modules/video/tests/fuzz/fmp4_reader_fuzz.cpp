// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイル（fragmented MP4）の読み取りのファジングのハーネス。異常終了と復旧で、
// 壊れたファイルや別のファイルを読むことがあるので、どんなバイト列でもクラッシュせず、
// 再生できる部分の長さがファイルの大きさを超えないことを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "vocroz/video/fmp4_reader.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace video = vocroz::video;
    const std::span<const std::uint8_t> bytes(data, size);
    const auto read_at = video::make_memory_read_at(bytes);
    if (const auto layout = video::scan_fmp4(size, read_at)) {
        if (layout.value().complete_bytes > size) {
            std::abort();
        }
    }
    static_cast<void>(video::read_fmp4_timeline(size, read_at));
    return 0;
}
