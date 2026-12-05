// SPDX-License-Identifier: AGPL-3.0-only
//
// 招待コード、招待 URL、vocroz:// の引数のパーサーのファジングのハーネス。
// 出演者が貼り付けた文字列や、他のアプリが URL スキームで渡す引数をそのまま受け取るので、
// どんな文字列でもクラッシュしないことと、受け付けた招待コードの正規形がもう一度受け付けられることを
// 確かめる。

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
        const auto again = vocroz::session::parse_invite_code(invite.value().normalized());
        if (!again || again.value().normalized() != invite.value().normalized()) {
            std::abort();
        }
    }
    return 0;
}
