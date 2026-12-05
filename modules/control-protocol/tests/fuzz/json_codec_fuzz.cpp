// SPDX-License-Identifier: AGPL-3.0-only
//
// UI とエンジンの間の JSON のデコーダーのファジングのハーネス。エンジンは名前付きパイプから、
// UI のホストは WebView
// から任意の文字列を受け取りうるので、どんな文字列でもクラッシュしないことと、
// デコードできたメッセージはエンコードし直しても同じ値に読めることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/control_protocol/json_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace cp = vocroz::control_protocol;
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    // エンコードし直した JSON がもう一度デコードできて、同じ JSON にエンコードされなければ、
    // エンコーダーとデコーダーの規則がずれている。libFuzzer にクラッシュとして報告させる。
    if (auto message = cp::decode_ui_to_engine(text)) {
        const auto encoded = cp::encode_ui_to_engine(message.value());
        auto again = cp::decode_ui_to_engine(encoded);
        if (!again || cp::encode_ui_to_engine(again.value()) != encoded) {
            std::abort();
        }
    }
    if (auto message = cp::decode_engine_to_ui(text)) {
        const auto encoded = cp::encode_engine_to_ui(message.value());
        auto again = cp::decode_engine_to_ui(encoded);
        if (!again || cp::encode_engine_to_ui(again.value()) != encoded) {
            std::abort();
        }
    }
    return 0;
}
