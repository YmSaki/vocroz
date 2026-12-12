// SPDX-License-Identifier: AGPL-3.0-only
//
// plugin_description_json.h の実装。

#include "detail/plugin_description_json.h"

#include <cstdint>
#include <string>
#include <utility>

#include "plugin_host_constants.h"

namespace vocroz::plugin_host::detail {
namespace {

using nlohmann::json;

std::optional<DescriptionJsonError> read_string(const json& object, const char* key,
                                                std::string& out) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) {
        return DescriptionJsonError::kMissingField;
    }
    const auto& value = it->get_ref<const std::string&>();
    if (value.size() > kMaxStringBytes) {
        return DescriptionJsonError::kInvalidValue;
    }
    out = value;
    return std::nullopt;
}

std::optional<DescriptionJsonError> read_channels(const json& object, const char* key,
                                                  std::size_t& out) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_unsigned()) {
        return DescriptionJsonError::kMissingField;
    }
    const auto value = it->get<std::uint64_t>();
    if (value > kMaxReportedChannels) {
        return DescriptionJsonError::kInvalidValue;
    }
    out = static_cast<std::size_t>(value);
    return std::nullopt;
}

}  // namespace

json description_to_json(const session::PluginDescription& description) {
    return {{"name", description.name},
            {"vendor", description.vendor},
            {"version", description.version},
            {"file_path", description.file_path},
            {"identifier", description.identifier},
            {"is_instrument", description.is_instrument},
            {"input_channels", description.input_channels},
            {"output_channels", description.output_channels}};
}

std::optional<DescriptionJsonError> description_from_json(const json& object,
                                                          session::PluginDescription& out) {
    if (!object.is_object()) {
        return DescriptionJsonError::kMissingField;
    }
    for (const auto& [key, field] :
         {std::pair{"name", &out.name}, std::pair{"vendor", &out.vendor},
          std::pair{"version", &out.version}, std::pair{"file_path", &out.file_path},
          std::pair{"identifier", &out.identifier}}) {
        if (const auto error = read_string(object, key, *field)) {
            return error;
        }
    }
    // 識別子が空だと、読み込むときにファイル内のプラグインを特定できない。
    if (out.identifier.empty() || out.file_path.empty()) {
        return DescriptionJsonError::kInvalidValue;
    }
    const auto instrument = object.find("is_instrument");
    if (instrument == object.end() || !instrument->is_boolean()) {
        return DescriptionJsonError::kMissingField;
    }
    out.is_instrument = instrument->get<bool>();
    if (const auto error = read_channels(object, "input_channels", out.input_channels)) {
        return error;
    }
    return read_channels(object, "output_channels", out.output_channels);
}

}  // namespace vocroz::plugin_host::detail
