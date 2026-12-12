// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機と親機の間の制御メッセージと MIDI レーンの本文のデコーダーのファジングのハーネス。
// 本文は信頼制御層で認証済みだが、相手の実装の不具合や古い版で壊れうるので、どんなバイト列でも
// クラッシュしないことと、デコードできたメッセージはエンコードし直しても同じ値に読めることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "wire/midi_message_codec.h"
#include "wire/peer_message_codec.h"

namespace {

// デコードできたものをエンコードし直して、同じ値にデコードできなければ、エンコーダーとデコーダーの
// 規則がずれている。libFuzzer にクラッシュとして報告させる。
template <typename Decode>
void expect_round_trip(std::span<const std::uint8_t> bytes, Decode decode) {
    auto decoded = decode(bytes);
    if (!decoded) {
        return;
    }
    const auto encoded = vocroz::session::wire::encode(decoded.value());
    const auto again = decode(std::span<const std::uint8_t>(encoded));
    if (!again || !(again.value() == decoded.value())) {
        std::abort();
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace wire = vocroz::session::wire;
    const std::span<const std::uint8_t> bytes(data, size);
    expect_round_trip(
        bytes, [](std::span<const std::uint8_t> b) { return wire::decode_client_to_host(b); });
    expect_round_trip(
        bytes, [](std::span<const std::uint8_t> b) { return wire::decode_host_to_client(b); });

    auto midi = wire::decode_midi(bytes);
    if (midi) {
        const auto encoded =
            midi.value().panic ? wire::encode_midi_panic() : wire::encode_midi(midi.value().events);
        const auto again = wire::decode_midi(encoded);
        if (!again || again.value() != midi.value()) {
            std::abort();
        }
    }
    return 0;
}
