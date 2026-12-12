// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa の単一インスタンスの引数の受け渡し（docs/adr/0048-single-instance-forwarding.md）の
// 要求のパーサーのファジングのハーネス。要求はパイプの相手（同じユーザーの別のプロセス）から届く
// 外部入力なので、どんな文字列でもクラッシュしないことと、受け付けた要求は書き直すと入力と同じ
// 文字列に戻る（同じ要求に複数の表記がない）ことを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "instance_forwarding.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace pa_desktop = vocroz::pa_desktop;
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    if (auto request = pa_desktop::decode_forward_request(text)) {
        if (pa_desktop::encode_forward_request(request.value()) != text) {
            std::abort();
        }
    }
    return 0;
}
