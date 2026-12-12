// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-plugin-host の間の制御メッセージのパーサーのファジングのハーネス。
// ホストの出力は不良プラグインを読み込んだプロセスが書くので壊れうるし、ホストの側も依頼を
// 検証してから使う。どんな行でもクラッシュしないことと、受け付けたメッセージは書き直しても
// 同じ値に読めることを、返事と依頼の両方で確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/plugin_host/host_messages.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace plugin_host = vocroz::plugin_host;
    const std::string_view line(reinterpret_cast<const char*>(data), size);

    if (auto reply = plugin_host::parse_host_reply(line)) {
        auto again =
            plugin_host::parse_host_reply(plugin_host::serialize_host_reply(reply.value()));
        if (!again || !(again.value() == reply.value())) {
            std::abort();
        }
    }
    if (auto request = plugin_host::parse_host_request(line)) {
        auto again =
            plugin_host::parse_host_request(plugin_host::serialize_host_request(request.value()));
        if (!again || !(again.value() == request.value())) {
            std::abort();
        }
    }
    return 0;
}
