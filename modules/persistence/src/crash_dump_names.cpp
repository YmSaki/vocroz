// SPDX-License-Identifier: AGPL-3.0-only
//
// vocroz/persistence/crash_dump_names.h の実装。

#include "vocroz/persistence/crash_dump_names.h"

#include "persistence_constants.h"

namespace vocroz::persistence {

std::string crash_dump_file_prefix(std::string_view process_name) {
    return std::string{process_name} + "-";
}

bool is_crash_dump_name(std::string_view file_name, std::string_view file_prefix) noexcept {
    return file_name.size() > file_prefix.size() + kCrashDumpExtension.size() &&
           file_name.starts_with(file_prefix) && file_name.ends_with(kCrashDumpExtension);
}

}  // namespace vocroz::persistence
