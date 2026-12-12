// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-scanner の出力（スキャン結果の JSON）のパーサーのファジングのハーネス。
// ヘルパーは不良プラグインを読み込んだプロセスなので、出力は壊れうる。どんな文字列でも
// クラッシュしないことと、受け付けた結果は書き直しても同じ値に読めることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/plugin_host/scan_messages.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace plugin_host = vocroz::plugin_host;
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    if (auto report = plugin_host::parse_scan_report(text)) {
        auto again =
            plugin_host::parse_scan_report(plugin_host::serialize_scan_report(report.value()));
        if (!again || !(again.value() == report.value())) {
            std::abort();
        }
    }
    return 0;
}
