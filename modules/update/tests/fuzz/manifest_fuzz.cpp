// SPDX-License-Identifier: AGPL-3.0-only
//
// 更新マニフェストのパーサーのファジングのハーネス。マニフェストはネットワークからダウンロードする
// 外部入力なので、どんなバイト列でもクラッシュしないことを確かめる。
// 署名のない入力は本文を読む前に拒否されるので、入力をそのまま渡すだけでは本文のパーサーまで
// 届かない。そこで入力を本文として固定の鍵で署名し、ManifestVerifier を通した結果と、本文を
// 直接読んだ結果が一致することも確かめる。受け付けたマニフェストは https の URL と上限内の
// 大きさを持ち、バージョンが同じ表記に戻ることも確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <variant>

#include "vocroz/update/manifest_verifier.h"
#include "vocroz/update/semantic_version.h"

#include "manifest_test_support.h"
#include "update_constants.h"
#include "wire/manifest_codec.h"

namespace {

namespace update = vocroz::update;

bool same_result(const update::ManifestResult& lhs, const update::ManifestResult& rhs) {
    if (lhs.index() != rhs.index()) {
        return false;
    }
    if (const auto* error = std::get_if<update::ManifestError>(&lhs)) {
        return *error == std::get<update::ManifestError>(rhs);
    }
    const auto& a = std::get<update::UpdateManifest>(lhs);
    const auto& b = std::get<update::UpdateManifest>(rhs);
    return a.version == b.version && a.package_url == b.package_url &&
           a.package_sha256 == b.package_sha256 && a.package_size == b.package_size &&
           a.publisher == b.publisher;
}

void check_accepted(const update::UpdateManifest& manifest) {
    constexpr std::string_view kHttps = "https://";
    if (manifest.package_url.size() <= kHttps.size() ||
        std::string_view{manifest.package_url}.substr(0, kHttps.size()) != kHttps) {
        std::abort();
    }
    if (manifest.package_size == 0 || manifest.package_size > update::kMaxPackageSize) {
        std::abort();
    }
    const auto version = update::parse_semantic_version(update::to_string(manifest.version));
    if (!version || !(*version == manifest.version)) {
        std::abort();
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const auto key = update::testing::make_key_pair(0x5A);
    static const update::ManifestVerifier verifier{key.public_key};
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    // 届いたままの入力。署名は偽造できないので、拒否されるだけで落ちないことを見る。
    (void)update::wire::split_signed_manifest(text);
    (void)verifier.verify(text);
    (void)update::parse_public_key_hex(text);

    const update::ManifestResult direct = update::wire::decode_manifest_body(text);
    if (const auto* manifest = std::get_if<update::UpdateManifest>(&direct)) {
        check_accepted(*manifest);
    }
    // 署名の行は本文の末尾の改行の後ろに続くので、本文が改行で終わるときだけ、署名を確かめた後の
    // 本文が入力と同じになる。
    if (text.empty() || text.back() == '\n') {
        const update::ManifestResult verified =
            verifier.verify(update::testing::sign_manifest(text, key));
        if (!same_result(direct, verified)) {
            std::abort();
        }
    }
    return 0;
}
