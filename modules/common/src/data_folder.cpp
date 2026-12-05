// SPDX-License-Identifier: AGPL-3.0-only
//
// data_folder.h の実装。

#include "vocroz/common/data_folder.h"

namespace vocroz::common {

std::filesystem::path default_data_dir_under(const std::filesystem::path& local_app_data) {
    // フォルダ名は ASCII だけなので、OS の文字コードによらず同じパスの要素になる。
    return local_app_data / std::filesystem::path{kDataFolderName};
}

}  // namespace vocroz::common
