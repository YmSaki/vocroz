// SPDX-License-Identifier: AGPL-3.0-only
//
// 招待、招待 URL、vocroz:// の引数のパーサーのファジングのハーネス。
// 出演者が貼り付けた文字列や、他のアプリが URL スキームで渡す引数をそのまま受け取るので、
// どんな文字列でもクラッシュしないことと、受け付けた招待の表示用の形と招待 URL が
// もう一度同じ招待として受け付けられることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/session/invite_code.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    (void)vocroz::session::parse_invite_code(text);
    auto invite = vocroz::session::parse_invite(text);
    if (invite) {
        const auto again = vocroz::session::parse_invite(invite.value().display());
        if (!again || !(again.value() == invite.value())) {
            std::abort();
        }
        const auto url = vocroz::session::make_invite_url("https://vocroz.example", invite.value());
        const auto from_url = vocroz::session::parse_invite(url);
        if (!from_url || !(from_url.value() == invite.value())) {
            std::abort();
        }
        const auto code = vocroz::session::parse_invite_code(invite.value().code.normalized());
        if (!code || !(code.value() == invite.value().code)) {
            std::abort();
        }
    }
    return 0;
}
