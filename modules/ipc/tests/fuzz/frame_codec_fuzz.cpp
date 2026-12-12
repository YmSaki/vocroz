// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きパイプの長さ付きフレームのデコーダーのファジングのハーネス。パイプの相手は別のプロセスで、
// 読み込みは任意の位置で切れるので、どんなバイト列をどんな区切りで渡してもクラッシュしないことを
// 確かめる。入力の先頭 1 バイトで区切りの大きさを決め、残りを受信したバイト列とする。
// 一度に渡したときと区切って渡したときで、取り出す本文の並びと失敗の有無が同じであること、
// 失敗しなければ、取り出した本文をフレームにし直して保持分をつなげると入力に戻ることを確かめる。

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "vocroz/ipc/frame_codec.h"

namespace {

struct Decoded {
    std::vector<std::string> messages;
    bool failed = false;
    std::size_t buffered = 0;
};

Decoded decode(std::span<const std::byte> bytes, std::size_t chunk) {
    vocroz::ipc::FrameDecoder decoder;
    Decoded decoded;
    const auto sink = [&decoded](std::string_view message) {
        decoded.messages.emplace_back(message);
    };
    for (std::size_t offset = 0; offset < bytes.size(); offset += chunk) {
        const auto piece = bytes.subspan(offset, std::min(chunk, bytes.size() - offset));
        if (!decoder.feed(piece, sink)) {
            decoded.failed = true;
            // 失敗した後は何も取り出さず、同じ失敗を返し続ける。
            const std::size_t before = decoded.messages.size();
            if (decoder.feed(piece, sink) || decoded.messages.size() != before ||
                decoder.buffered_bytes() != 0) {
                std::abort();
            }
            break;
        }
    }
    decoded.buffered = decoder.buffered_bytes();
    return decoded;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    // 区切りは 1〜64 バイト。長さの前置き（4 バイト）の途中で切れる場合を含める。
    constexpr std::size_t kMaxChunk = 64;
    const std::size_t chunk = (static_cast<std::size_t>(data[0]) % kMaxChunk) + 1;
    const std::span<const std::byte> bytes{reinterpret_cast<const std::byte*>(data + 1), size - 1};

    const Decoded whole = decode(bytes, std::max<std::size_t>(bytes.size(), 1));
    const Decoded pieces = decode(bytes, chunk);
    if (whole.messages != pieces.messages || whole.failed != pieces.failed) {
        std::abort();
    }
    if (!whole.failed) {
        std::string rebuilt;
        for (const auto& message : whole.messages) {
            const auto frame = vocroz::ipc::encode_frame(message);
            if (!frame) {
                std::abort();
            }
            rebuilt += frame.value();
        }
        if (rebuilt.size() + whole.buffered != bytes.size() || pieces.buffered != whole.buffered ||
            rebuilt != std::string_view(reinterpret_cast<const char*>(data + 1), rebuilt.size())) {
            std::abort();
        }
    }
    return 0;
}
