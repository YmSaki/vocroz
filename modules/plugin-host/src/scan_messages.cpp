// SPDX-License-Identifier: AGPL-3.0-only
//
// scan_messages.h の実装。nlohmann/json は例外を使わない形（parse の第 3 引数を false）で呼ぶ。

#include "vocroz/plugin_host/scan_messages.h"

#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

#include "detail/plugin_description_json.h"
#include "plugin_host_constants.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;
using nlohmann::json;

// 記述を読む。読めたら std::nullopt、読めなければその理由を返す。
std::optional<ScanMessageError> read_plugin(const json& object, PluginDescription& out) {
    const auto error = detail::description_from_json(object, out);
    if (!error) {
        return std::nullopt;
    }
    switch (*error) {
        case detail::DescriptionJsonError::kMissingField:
            return ScanMessageError::kMissingField;
        case detail::DescriptionJsonError::kInvalidValue:
            return ScanMessageError::kInvalidValue;
    }
    return ScanMessageError::kInvalidValue;
}

}  // namespace

std::string serialize_scan_report(const ScanReport& report) {
    json plugins = json::array();
    for (const PluginDescription& plugin : report.plugins) {
        plugins.push_back(detail::description_to_json(plugin));
    }
    const json root = {{"version", kScanReportVersion}, {"plugins", std::move(plugins)}};
    // 不正な UTF-8 の名前を報告するプラグインがあっても出力が壊れないよう、置換して書く。
    return root.dump(-1, ' ', false, json::error_handler_t::replace);
}

common::Result<ScanReport, ScanMessageError> parse_scan_report(std::string_view text) {
    const json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return make_unexpected(ScanMessageError::kMalformedJson);
    }
    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_integer()) {
        return make_unexpected(ScanMessageError::kMissingField);
    }
    if (version->get<std::int64_t>() != kScanReportVersion) {
        return make_unexpected(ScanMessageError::kUnsupportedVersion);
    }
    const auto plugins = root.find("plugins");
    if (plugins == root.end() || !plugins->is_array()) {
        return make_unexpected(ScanMessageError::kMissingField);
    }
    if (plugins->size() > kMaxPluginsPerFile) {
        return make_unexpected(ScanMessageError::kInvalidValue);
    }
    ScanReport report;
    report.plugins.reserve(plugins->size());
    for (const json& entry : *plugins) {
        PluginDescription plugin;
        if (const auto error = read_plugin(entry, plugin)) {
            return make_unexpected(*error);
        }
        report.plugins.push_back(std::move(plugin));
    }
    return report;
}

}  // namespace vocroz::plugin_host
