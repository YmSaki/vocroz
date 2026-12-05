// SPDX-License-Identifier: AGPL-3.0-only
//
// ランデブーサーバーの招待 API の応答（HTTP の状態コードと JSON の本文）の検証のファジングの
// ハーネス。サーバーの不具合や途中の機器で応答が壊れうるので、どんな状態コードと本文でも
// クラッシュしないことを確かめる。

#include <cstddef>
#include <cstdint>
#include <string>

#include "vocroz/network/ports/https_transport.h"
#include "vocroz/session/invite_code.h"

#include "wire/base64url.h"
#include "wire/invite_api_codec.h"

namespace {

// 応答の検証は、要求した招待コードとの一致も確かめる。固定のコードで足りる。
constexpr const char* kRequestedCode = "ABCDE-12345";

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace wire = vocroz::network::wire;
    if (size < 2) {
        return 0;
    }
    // 先頭の 2
    // バイトを状態コードにする。成功（200、201）と失敗（4xx、5xx）の分岐をどちらも通すため、 範囲を
    // 0〜999 に絞る。
    vocroz::network::HttpResponse response;
    response.status = ((data[0] << 8) | data[1]) % 1000;
    response.body.assign(reinterpret_cast<const char*>(data + 2), size - 2);

    (void)wire::decode_register_response(response);
    const auto requested = vocroz::session::parse_invite_code(kRequestedCode);
    if (requested) {
        (void)wire::decode_resolve_response(requested.value(), response);
    }
    (void)wire::decode_base64url(response.body);
    return 0;
}
