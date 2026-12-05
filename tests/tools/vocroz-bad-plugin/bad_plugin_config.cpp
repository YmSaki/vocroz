// SPDX-License-Identifier: AGPL-3.0-only
//
// parse_bad_plugin_config()（bad_plugin_config.h）の実装。

#include "bad_plugin_config.h"

#include <array>
#include <charconv>
#include <optional>
#include <set>
#include <utility>

namespace vocroz::tools {
namespace {

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r";
    const auto first = text.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(kSpaces);
    return text.substr(first, last - first + 1);
}

template <typename Enum, std::size_t N>
std::optional<Enum> lookup(std::string_view value,
                           const std::array<std::pair<std::string_view, Enum>, N>& table) {
    for (const auto& [name, item] : table) {
        if (name == value) {
            return item;
        }
    }
    return std::nullopt;
}

constexpr std::array<std::pair<std::string_view, BadPluginLoadFault>, 5> kLoadFaults{{
    {"none", BadPluginLoadFault::kNone},
    {"crash-on-module-load", BadPluginLoadFault::kCrashOnModuleLoad},
    {"crash-in-constructor", BadPluginLoadFault::kCrashInConstructor},
    {"hang-in-constructor", BadPluginLoadFault::kHangInConstructor},
    {"crash-in-prepare", BadPluginLoadFault::kCrashInPrepare},
}};

constexpr std::array<std::pair<std::string_view, BadPluginProcessMode>, 3> kProcessModes{{
    {"normal", BadPluginProcessMode::kNormal},
    {"crash", BadPluginProcessMode::kCrash},
    {"hang", BadPluginProcessMode::kHang},
}};

std::optional<int> parse_latency(std::string_view value) {
    int latency = 0;
    const auto* end = value.data() + value.size();
    const auto [ptr, error] = std::from_chars(value.data(), end, latency);
    if (error != std::errc{} || ptr != end || latency < 0 ||
        latency > kBadPluginMaxLatencySamples) {
        return std::nullopt;
    }
    return latency;
}

}  // namespace

std::variant<BadPluginConfig, BadPluginConfigError> parse_bad_plugin_config(std::string_view text) {
    BadPluginConfig config;
    std::set<std::string_view> seen;
    int line_number = 0;
    while (!text.empty()) {
        ++line_number;
        const auto newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
        if (const auto comment = line.find('#'); comment != std::string_view::npos) {
            line = line.substr(0, comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            return BadPluginConfigError{line_number, "expected key=value"};
        }
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(line.substr(equals + 1));
        // 同じキーを 2 度書いたら、どちらが効くか迷わせないよう誤りにする。
        if (!seen.insert(key).second) {
            return BadPluginConfigError{line_number, "duplicate key: " + std::string(key)};
        }
        if (key == "load") {
            const auto fault = lookup(value, kLoadFaults);
            if (!fault) {
                return BadPluginConfigError{line_number, "unknown load: " + std::string(value)};
            }
            config.load = *fault;
        } else if (key == "process") {
            const auto mode = lookup(value, kProcessModes);
            if (!mode) {
                return BadPluginConfigError{line_number, "unknown process: " + std::string(value)};
            }
            config.process = *mode;
        } else if (key == "latency") {
            const auto latency = parse_latency(value);
            if (!latency) {
                return BadPluginConfigError{line_number,
                                            "latency must be 0-48000: " + std::string(value)};
            }
            config.latency_samples = *latency;
        } else {
            return BadPluginConfigError{line_number, "unknown key: " + std::string(key)};
        }
    }
    return config;
}

}  // namespace vocroz::tools
