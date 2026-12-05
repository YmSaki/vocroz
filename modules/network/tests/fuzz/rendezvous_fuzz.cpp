// SPDX-License-Identifier: AGPL-3.0-only
//
// ランデブーサーバーから UDP
// で届くメッセージ（REGISTERED、PUNCH）のパーサーのファジングのハーネス。 UDP
// の送信元は偽れるので、どんなデータグラムでもクラッシュしないことを確かめる。

#include <cstddef>
#include <cstdint>
#include <span>

#include "wire/rendezvous_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace wire = vocroz::network::wire;
    const std::span<const std::uint8_t> datagram(data, size);
    // 受信の振り分けと同じ順に、形を確かめてから各メッセージとして読む。
    if (wire::is_rendezvous_message(datagram)) {
        (void)wire::parse_registered(datagram);
        (void)wire::parse_punch(datagram);
    }
    return 0;
}
