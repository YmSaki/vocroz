// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージのデコーダーのファジングのハーネス。どちらのプロセスも
// パイプから任意の文字列を受け取りうるので、どんな文字列でもクラッシュしないことと、デコード
// できたメッセージはエンコードし直しても同じ値に読めることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/video/link_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace video = vocroz::video;
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    if (auto message = video::decode_video_to_engine(text)) {
        auto again = video::decode_video_to_engine(video::encode_video_to_engine(message.value()));
        if (!again || again.value() != message.value()) {
            std::abort();
        }
    }
    if (auto message = video::decode_engine_to_video(text)) {
        auto again = video::decode_engine_to_video(video::encode_engine_to_video(message.value()));
        if (!again || again.value() != message.value()) {
            std::abort();
        }
    }
    return 0;
}
