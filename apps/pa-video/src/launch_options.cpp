// SPDX-License-Identifier: AGPL-3.0-only
//
// launch_options.h の実装。

#include "launch_options.h"

#include <charconv>
#include <optional>
#include <string_view>

namespace vocroz::pa_video {
namespace {

// "--name=value" の value を取り出す。name が一致しなければ std::nullopt。
[[nodiscard]] std::optional<std::string_view> value_of(std::string_view arg,
                                                       std::string_view name) {
    if (arg.size() <= name.size() || arg.substr(0, name.size()) != name ||
        arg[name.size()] != '=') {
        return std::nullopt;
    }
    return arg.substr(name.size() + 1);
}

// --log-level の値。pa-engine と同じ 4 段階だけを受け付ける。
[[nodiscard]] std::optional<common::LogLevel> parse_log_level(std::string_view value) {
    if (value == "error") {
        return common::LogLevel::kError;
    }
    if (value == "warn") {
        return common::LogLevel::kWarning;
    }
    if (value == "info") {
        return common::LogLevel::kInfo;
    }
    if (value == "debug") {
        return common::LogLevel::kDebug;
    }
    return std::nullopt;
}

// ハンドルの値（10 進数、0 でない）。符号や余計な文字は受け付けない。
[[nodiscard]] std::optional<std::uintptr_t> parse_handle(std::string_view value) {
    std::uintptr_t handle = 0;
    const auto* end = value.data() + value.size();
    const auto [ptr, error] = std::from_chars(value.data(), end, handle);
    if (value.empty() || error != std::errc{} || ptr != end || handle == 0) {
        return std::nullopt;
    }
    return handle;
}

}  // namespace

std::variant<LaunchOptions, LaunchError> parse_launch_options(common::Args args) {
    LaunchOptions options;
    bool has_log_level = false;

    for (const char* raw : args) {
        const std::string_view arg{raw};
        if (arg == "--version") {
            options.command = Command::kVersion;
        } else if (const auto data = value_of(arg, "--data-dir")) {
            if (data->empty() || !options.data_dir.empty()) {
                return LaunchError{"--data-dir には空でないパスを 1 回だけ指定します"};
            }
            options.data_dir = std::string{*data};
        } else if (const auto level = value_of(arg, "--log-level")) {
            const auto parsed = parse_log_level(*level);
            if (!parsed || has_log_level) {
                return LaunchError{
                    "--log-level には error、warn、info、debug のどれかを 1 回だけ指定します"};
            }
            options.log_level = *parsed;
            has_log_level = true;
        } else if (const auto feed = value_of(arg, "--audio-feed")) {
            const auto handle = parse_handle(*feed);
            if (!handle || options.audio_feed_handle != 0) {
                return LaunchError{"--audio-feed には 0 でないハンドルの値を 1 回だけ指定します"};
            }
            options.audio_feed_handle = *handle;
        } else {
            return LaunchError{"未知の引数です: " + std::string{arg}};
        }
    }
    if (options.command == Command::kRun &&
        (options.data_dir.empty() || options.audio_feed_handle == 0)) {
        return LaunchError{"--data-dir と --audio-feed を指定します（pa-engine が起動します）"};
    }
    return options;
}

}  // namespace vocroz::pa_video
