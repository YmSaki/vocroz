// SPDX-License-Identifier: AGPL-3.0-only
//
// stream_output.h の実装。

#include "vocroz/video/stream_output.h"

#include <algorithm>

namespace vocroz::video {
namespace {

// 制御文字（C0 と DEL）。libsrt と受信側の表示とログの行を乱さないよう、どの文字列の欄にも
// 許さない。
bool has_control(const std::string& text) noexcept {
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7F;
    });
}

}  // namespace

bool is_valid_stream_passphrase(const std::string& passphrase) noexcept {
    return passphrase.size() >= kMinStreamPassphraseBytes &&
           passphrase.size() <= kMaxStreamPassphraseBytes && !has_control(passphrase);
}

bool is_valid_stream_settings(const StreamTarget& target) noexcept {
    return target.host.size() <= kMaxStreamHostBytes && !has_control(target.host) &&
           target.port != 0 && target.latency_ms >= kMinStreamLatencyMs &&
           target.latency_ms <= kMaxStreamLatencyMs &&
           target.stream_id.size() <= kMaxStreamIdBytes && !has_control(target.stream_id);
}

bool is_valid_stream_target(const StreamTarget& target) noexcept {
    return !target.host.empty() && is_valid_stream_settings(target) &&
           is_valid_stream_passphrase(target.passphrase);
}

}  // namespace vocroz::video
