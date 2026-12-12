// SPDX-License-Identifier: AGPL-3.0-only
//
// previous_exit.h の実装。

#include "previous_exit.h"

#include "vocroz/persistence/crash_dump_names.h"

#include "engine_constants.h"

namespace vocroz::engine {
namespace {

// pa-engine のダンプだけを見る。remote-pa も同じフォルダにダンプを書くので、それで pa-engine の
// 異常終了とみなさないように。
[[nodiscard]] bool is_engine_dump_name(std::string_view file_name) {
    static const std::string prefix = persistence::crash_dump_file_prefix(kCrashDumpProcessName);
    return persistence::is_crash_dump_name(file_name, prefix);
}

// 記録の 1 行目。形式を変えたら版を上げ、古い版は読めない形として扱う（異常終了の側に倒す）。
constexpr std::string_view kRecordHeader = "vocroz-engine-run/1";
constexpr std::string_view kStateKey = "state=";
constexpr std::string_view kDumpKey = "newest_dump=";
constexpr std::string_view kRunning = "running";
constexpr std::string_view kClean = "clean";

struct ParsedRecord {
    RunState state = RunState::kRunning;
    std::string newest_dump;
};

// 次の改行までを 1 行として取り出し、text を進める。改行がなければ残りすべて。
[[nodiscard]] std::string_view take_line(std::string_view& text) {
    const auto end = text.find('\n');
    const auto line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    return line;
}

[[nodiscard]] std::optional<ParsedRecord> parse_record(std::string_view text) {
    if (take_line(text) != kRecordHeader) {
        return std::nullopt;
    }
    const auto state_line = take_line(text);
    const auto dump_line = take_line(text);
    if (!text.empty() || !state_line.starts_with(kStateKey) || !dump_line.starts_with(kDumpKey)) {
        return std::nullopt;
    }
    ParsedRecord record;
    const auto state = state_line.substr(kStateKey.size());
    if (state == kRunning) {
        record.state = RunState::kRunning;
    } else if (state == kClean) {
        record.state = RunState::kClean;
    } else {
        return std::nullopt;
    }
    const auto dump = dump_line.substr(kDumpKey.size());
    if (!dump.empty() && !is_engine_dump_name(dump)) {
        return std::nullopt;
    }
    record.newest_dump = std::string{dump};
    return record;
}

}  // namespace

std::string format_run_record(RunState state, std::string_view newest_dump) {
    std::string text{kRecordHeader};
    text += '\n';
    text += kStateKey;
    text += state == RunState::kClean ? kClean : kRunning;
    text += '\n';
    text += kDumpKey;
    text += newest_dump;
    text += '\n';
    return text;
}

PreviousExit judge_previous_exit(const std::optional<std::string>& record,
                                 const std::vector<std::string>& crash_dir_files) {
    if (!record) {
        return PreviousExit::kNoRecord;
    }
    const auto parsed = parse_record(*record);
    // 読めない記録は、書いている途中で落ちたか壊れたもの。知らせすぎのほうが、知らせないより
    // 安全なので（ミュートを確かめてもらうだけで済む）、異常終了として扱う。
    if (!parsed || parsed->state == RunState::kRunning) {
        return PreviousExit::kUnclean;
    }
    // 正常終了の記録を書いた後（破棄の途中）に落ちると、記録より新しいダンプが残る。
    const auto newest = newest_crash_dump(crash_dir_files);
    return newest > parsed->newest_dump ? PreviousExit::kUnclean : PreviousExit::kClean;
}

std::string newest_crash_dump(const std::vector<std::string>& crash_dir_files) {
    std::string newest;
    for (const auto& name : crash_dir_files) {
        if (is_engine_dump_name(name) && name > newest) {
            newest = name;
        }
    }
    return newest;
}

}  // namespace vocroz::engine
