// SPDX-License-Identifier: AGPL-3.0-only
//
// 現行版のポインターファイル（current.txt）とバージョン別フォルダの名前のパーサーのファジングの
// ハーネス。どちらもディスク上の外部入力で、起動スタブと pa-updater が読むので、どんなバイト列でも
// クラッシュしないことを確かめる。読めたポインターは書き直すと入力と同じテキストに戻ること
// （同じ内容に複数の表記がないこと）と、フォルダの名前も同じ名前に戻ることを確かめる。

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "vocroz/update/install_pointer.h"
#include "vocroz/update/semantic_version.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    namespace update = vocroz::update;
    const std::string_view text(reinterpret_cast<const char*>(data), size);

    if (const auto pointer = update::parse_install_pointer(text)) {
        if (update::serialize_install_pointer(*pointer) != text) {
            std::abort();
        }
    }
    if (const auto version = update::parse_version_directory_name(text)) {
        if (update::version_directory_name(*version) != text) {
            std::abort();
        }
    }
    if (const auto version = update::parse_semantic_version(text)) {
        if (update::to_string(*version) != text) {
            std::abort();
        }
    }
    return 0;
}
