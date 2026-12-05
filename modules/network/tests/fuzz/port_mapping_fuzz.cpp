// SPDX-License-Identifier: AGPL-3.0-only
//
// ゲートウェイから届く自動ポート開放の応答（PCP、NAT-PMP）のパーサーのファジングのハーネス。
// LAN の誰でも応答を送れるので、どんなデータグラムでもクラッシュしないことを確かめる。

#include <cstddef>
#include <cstdint>
#include <span>

#include "wire/nat_pmp_codec.h"
#include "wire/pcp_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace wire = vocroz::network::wire;
    const std::span<const std::uint8_t> datagram(data, size);
    (void)wire::parse_pcp_map_response(datagram);
    (void)wire::is_nat_pmp_response(datagram);
    (void)wire::parse_nat_pmp_external_address_response(datagram);
    (void)wire::parse_nat_pmp_map_response(datagram);
    return 0;
}
