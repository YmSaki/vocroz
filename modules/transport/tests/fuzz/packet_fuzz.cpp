// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機と親機の間の UDP パケットのパーサー（固定ヘッダー、メディアの平文、制御パケットの平文）の
// ファジングのハーネス。ヘッダーは認証前の値、平文は認証済みでも相手の実装の不具合で壊れうるので、
// どんなバイト列でもクラッシュせず、成功か失敗のどちらかを返すことを確かめる。

#include <cstddef>
#include <cstdint>
#include <span>

#include "vocroz/transport/media_payload.h"
#include "vocroz/transport/packet_header.h"

#include "wire/control_frame_codec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> bytes(data, size);
    // 1 つの入力を 3 つのパーサーに渡す。どれも同じ受信経路で同じ長さのバイト列を受け取るため。
    (void)vocroz::transport::parse_packet_header(bytes);
    (void)vocroz::transport::decode_media_payload(bytes);
    (void)vocroz::transport::wire::parse_control_frames(bytes);
    return 0;
}
