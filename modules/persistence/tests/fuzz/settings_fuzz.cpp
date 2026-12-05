// SPDX-License-Identifier: AGPL-3.0-only
//
// 設定ファイル（親機と子機の設定、プラグインの状態、プラグインのスキャンの記録）のデコーダーの
// ファジングのハーネス。ファイルは手で編集されたり、書き込みの途中で壊れたりしうるので、
// どんな文字列でもクラッシュしないことと、読めた設定は書き直しても同じ値に読めることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "plugin_catalog_codec.h"
#include "plugin_state_codec.h"
#include "settings_codec.h"

namespace {

// 書き直した JSON が読めないか、読めても同じ JSON に書けなければ、エンコーダーとデコーダーの
// 規則がずれている（保存した設定を次の起動で読めなくなる）。libFuzzer
// にクラッシュとして報告させる。
template <typename Decode, typename Encode>
void expect_round_trip(std::string_view text, Decode decode, Encode encode) {
    const auto decoded = decode(text);
    if (!decoded) {
        return;
    }
    const auto encoded = encode(*decoded);
    const auto again = decode(encoded);
    if (!again || encode(*again) != encoded) {
        std::abort();
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace persistence = vocroz::persistence;
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    expect_round_trip(
        text, [](std::string_view t) { return persistence::decode_host_settings(t); },
        [](const auto& v) { return persistence::encode_host_settings(v); });
    expect_round_trip(
        text, [](std::string_view t) { return persistence::decode_client_settings(t); },
        [](const auto& v) { return persistence::encode_client_settings(v); });
    expect_round_trip(
        text, [](std::string_view t) { return persistence::decode_plugin_states(t); },
        [](const auto& v) { return persistence::encode_plugin_states(v); });
    expect_round_trip(
        text, [](std::string_view t) { return persistence::decode_plugin_catalog(t); },
        [](const auto& v) { return persistence::encode_plugin_catalog(v); });
    return 0;
}
