// SPDX-License-Identifier: AGPL-3.0-only
//
// MPEG-TS の多重化のファジングのハーネス。多重化はエンコーダー（OS の MFT、GPU のベンダーの
// MFT を含む）が出した任意のバイト列を受け取り、外部の受信機へ送るので、どんな中身、大きさ、
// 時刻、IDR の印の並びでもクラッシュせず、出力が 188 バイトのパケットの並びで、どのパケットも
// 同期バイトで始まり、PID ごとの連続性カウンターが途切れないことを確かめる。
//
// 入力の読み方: 先頭の 1 バイトで操作（下位 2 ビット: 0 = 映像、1 = IDR の映像、2 = 音声、
// 3 = 長さ 0 の操作）、続く 2 バイトで中身の長さ、続く 5 バイトで PTS、その後ろに中身。

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>

#include "wire/mpegts_muxer.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace wire = vocroz::video::wire;
    constexpr std::size_t kHeader = 8;
    std::span<const std::uint8_t> input(data, size);
    wire::MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    while (input.size() >= kHeader) {
        const std::uint8_t op = input[0] & 0x03;
        std::size_t length = (static_cast<std::size_t>(input[1]) << 8) | input[2];
        std::uint64_t pts = 0;
        for (std::size_t i = 3; i < kHeader; ++i) {
            pts = (pts << 8) | input[i];
        }
        input = input.subspan(kHeader);
        if (length > input.size()) {
            length = input.size();
        }
        const auto payload = input.subspan(0, op == 3 ? 0 : length);
        input = input.subspan(length);
        switch (op) {
            case 0:
            case 1:
                static_cast<void>(muxer.write_video(payload, pts, op == 1, out));
                break;
            default:
                static_cast<void>(muxer.write_audio(payload, pts, out));
                break;
        }
    }
    if (out.size() % wire::kTsPacketBytes != 0) {
        std::abort();
    }
    // PID ごとの次の連続性カウンター（13 ビットの PID の分の表）。
    std::array<int, 0x2000> next{};
    next.fill(-1);
    for (std::size_t at = 0; at < out.size(); at += wire::kTsPacketBytes) {
        if (out[at] != wire::kTsSyncByte) {
            std::abort();
        }
        const auto pid = static_cast<std::size_t>(((out[at + 1] & 0x1F) << 8) | out[at + 2]);
        const int counter = out[at + 3] & 0x0F;
        if (next[pid] >= 0 && next[pid] != counter) {
            std::abort();
        }
        next[pid] = (counter + 1) & 0x0F;
        // 適応フィールドがパケットからはみ出さない。
        if ((out[at + 3] & 0x20) != 0 && out[at + 4] > wire::kTsPacketBytes - 5) {
            std::abort();
        }
    }
    return 0;
}
