// SPDX-License-Identifier: AGPL-3.0-only
//
// run_record_file.h の実装。

#include "run_record_file.h"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace vocroz::engine {
namespace {

// 記録はヘッダーと 2 行だけなので、これより大きいファイルは記録ではない（読み切らずに不正とする）。
constexpr std::uintmax_t kMaxRecordBytes = 4096;

[[nodiscard]] std::optional<std::string> read_record(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return std::nullopt;
    }
    const auto size = std::filesystem::file_size(file, error);
    if (error || size > kMaxRecordBytes) {
        // ファイルはあるのに読めない記録は、異常終了の側に倒す（judge_previous_exit()）。
        return std::string{};
    }
    std::ifstream in{file, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

[[nodiscard]] std::vector<std::string> list_file_names(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(dir, error)) {
        const auto u8 = entry.path().filename().u8string();
        names.emplace_back(u8.begin(), u8.end());
    }
    return names;
}

}  // namespace

RunRecordFile::RunRecordFile(std::filesystem::path record_file, std::filesystem::path crash_dir,
                             common::Logger& logger)
    : record_file_(std::move(record_file)), crash_dir_(std::move(crash_dir)), logger_(logger) {}

PreviousExit RunRecordFile::begin() {
    const auto previous =
        judge_previous_exit(read_record(record_file_), list_file_names(crash_dir_));
    begun_ = true;
    write(RunState::kRunning);
    return previous;
}

void RunRecordFile::mark_clean() {
    if (!begun_) {
        return;
    }
    write(RunState::kClean);
}

void RunRecordFile::write(RunState state) {
    const auto text = format_run_record(state, newest_crash_dump(list_file_names(crash_dir_)));
    // 書きかけで落ちても古い記録か新しい記録のどちらかが残るよう、一時ファイルに書いて置き換える。
    auto temporary = record_file_;
    temporary += ".tmp";
    {
        std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
        out << text;
        out.flush();
        if (!out) {
            logger_.log(common::LogLevel::kWarning, "エンジンの実行の記録を書けませんでした");
            return;
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, record_file_, error);
    if (error) {
        logger_.log(common::LogLevel::kWarning, "エンジンの実行の記録を置き換えられませんでした");
        std::filesystem::remove(temporary, error);
    }
}

}  // namespace vocroz::engine
