// SPDX-License-Identifier: AGPL-3.0-only
//
// host_messages.h の実装。nlohmann/json は例外を使わない形（parse の第 3 引数を false）で呼ぶ。
// プラグインの状態は、JSON の文字列に入れられる 16 進数の文字列で運ぶ。

#include "vocroz/plugin_host/host_messages.h"

#include <array>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>

#include <nlohmann/json.hpp>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/isolated_block_channel.h"

#include "detail/plugin_description_json.h"
#include "detail/shared_object_name.h"
#include "plugin_host_constants.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;
using nlohmann::json;

// 種類の名前。行の "type" に書く。
constexpr const char* kTypeLoad = "load";
constexpr const char* kTypeSaveState = "save_state";
constexpr const char* kTypeRestoreState = "restore_state";
constexpr const char* kTypeOpenEditor = "open_editor";
constexpr const char* kTypeCloseEditor = "close_editor";
constexpr const char* kTypeLoaded = "loaded";
constexpr const char* kTypeLoadFailed = "load_failed";
constexpr const char* kTypeState = "state";
constexpr const char* kTypeDone = "done";
constexpr const char* kTypeFailed = "failed";
constexpr const char* kTypeEditorClosed = "editor_closed";

// 読み込みの失敗の区分の名前。
constexpr const char* kLoadErrorNotFound = "not_found";
constexpr const char* kLoadErrorInstantiateFailed = "instantiate_failed";
constexpr const char* kLoadErrorUnsupportedLayout = "unsupported_layout";

constexpr std::array<char, 16> kHexDigits{'0', '1', '2', '3', '4', '5', '6', '7',
                                          '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

std::string to_hex(const std::vector<std::uint8_t>& bytes) {
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const std::uint8_t byte : bytes) {
        text.push_back(kHexDigits[byte >> 4U]);
        text.push_back(kHexDigits[byte & 0x0FU]);
    }
    return text;
}

std::optional<std::uint8_t> hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return static_cast<std::uint8_t>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<std::uint8_t>(c - 'a' + 10);
    }
    return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> from_hex(std::string_view text) {
    if (text.size() % 2 != 0 || text.size() / 2 > kMaxHostStateBytes) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const auto high = hex_value(text[i]);
        const auto low = hex_value(text[i + 1]);
        if (!high || !low) {
            return std::nullopt;
        }
        bytes.push_back(static_cast<std::uint8_t>((*high << 4U) | *low));
    }
    return bytes;
}

const char* load_error_name(session::PluginLoadError error) {
    switch (error) {
        case session::PluginLoadError::kNotFound:
            return kLoadErrorNotFound;
        case session::PluginLoadError::kInstantiateFailed:
            return kLoadErrorInstantiateFailed;
        case session::PluginLoadError::kUnsupportedLayout:
            return kLoadErrorUnsupportedLayout;
        case session::PluginLoadError::kHostLost:
        case session::PluginLoadError::kNotResponding:
            // ホストの終了と応答なしは pa-engine の側が見て決める理由で、ホストは送らない。
            // 万一送るときは、読み込めなかったことだけを伝える。
            return kLoadErrorInstantiateFailed;
    }
    return kLoadErrorInstantiateFailed;
}

std::optional<session::PluginLoadError> load_error_from_name(std::string_view name) {
    if (name == kLoadErrorNotFound) {
        return session::PluginLoadError::kNotFound;
    }
    if (name == kLoadErrorInstantiateFailed) {
        return session::PluginLoadError::kInstantiateFailed;
    }
    if (name == kLoadErrorUnsupportedLayout) {
        return session::PluginLoadError::kUnsupportedLayout;
    }
    return std::nullopt;
}

// 見出し（バージョン、番号、種類）を読む。読めたら種類を返す。
struct Header {
    std::uint64_t id = 0;
    std::string type;
};

common::Result<std::pair<json, Header>, HostMessageError> read_header(std::string_view line) {
    if (line.size() > kMaxHostMessageBytes) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    json root = json::parse(line, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return make_unexpected(HostMessageError::kMalformedJson);
    }
    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_integer()) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    if (version->get<std::int64_t>() != kHostMessageVersion) {
        return make_unexpected(HostMessageError::kUnsupportedVersion);
    }
    const auto id = root.find("id");
    const auto type = root.find("type");
    if (id == root.end() || !id->is_number_unsigned() || type == root.end() || !type->is_string()) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    Header header{id->get<std::uint64_t>(), type->get<std::string>()};
    return std::pair{std::move(root), std::move(header)};
}

// 文字列のフィールドを読む。ないか型が違えば std::nullopt。
std::optional<std::string> read_string(const json& root, const char* key, std::size_t max_bytes) {
    const auto it = root.find(key);
    if (it == root.end() || !it->is_string()) {
        return std::nullopt;
    }
    auto value = it->get<std::string>();
    if (value.size() > max_bytes) {
        return std::nullopt;
    }
    return value;
}

common::Result<HostRequestBody, HostMessageError> read_load(const json& root) {
    HostLoadRequest request;
    const auto plugin = root.find("plugin");
    if (plugin == root.end()) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    if (const auto error = detail::description_from_json(*plugin, request.description)) {
        return make_unexpected(*error == detail::DescriptionJsonError::kMissingField
                                   ? HostMessageError::kMissingField
                                   : HostMessageError::kInvalidValue);
    }
    auto memory = read_string(root, "memory", detail::kMaxSharedObjectNameBytes);
    auto signal = read_string(root, "signal", detail::kMaxSharedObjectNameBytes);
    if (!memory || !signal) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    // 区切り文字を含む名前で、ほかの名前空間のオブジェクトを開かないよう、ここで確かめる。
    if (!detail::is_valid_shared_object_name(*memory) ||
        !detail::is_valid_shared_object_name(*signal)) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    request.memory_name = std::move(*memory);
    request.signal_name = std::move(*signal);
    return HostRequestBody{std::move(request)};
}

// 状態のフィールドを読む。
common::Result<std::vector<std::uint8_t>, HostMessageError> read_state(const json& root) {
    const auto it = root.find("state");
    if (it == root.end() || !it->is_string()) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    auto bytes = from_hex(it->get_ref<const std::string&>());
    if (!bytes) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    return std::move(*bytes);
}

// 符号なし整数のフィールドを読む。ないか型が違えば kMissingField、max を超えれば kInvalidValue。
common::Result<std::uint64_t, HostMessageError> read_unsigned(const json& root, const char* key,
                                                              std::uint64_t max) {
    const auto it = root.find(key);
    if (it == root.end() || !it->is_number_unsigned()) {
        return make_unexpected(HostMessageError::kMissingField);
    }
    const auto value = it->get<std::uint64_t>();
    if (value > max) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    return value;
}

common::Result<HostReplyBody, HostMessageError> read_loaded(const json& root) {
    // グラフのノードが受け付けるのは入力 0〜2、出力 1〜2 チャンネル。遅延は PDC の上限で
    // 検証するので、ここでは 32 ビットに収まることだけを確かめる。
    const auto inputs = read_unsigned(root, "inputs", kIsolatedMaxChannels);
    const auto outputs = read_unsigned(root, "outputs", kIsolatedMaxChannels);
    const auto latency = read_unsigned(root, "latency_samples", UINT32_MAX);
    for (const auto* field : {&inputs, &outputs, &latency}) {
        if (!*field) {
            return make_unexpected(field->error());
        }
    }
    if (outputs.value() == 0) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    return HostReplyBody{HostLoadedReply{
        {static_cast<std::size_t>(inputs.value()), static_cast<std::size_t>(outputs.value())},
        static_cast<std::size_t>(latency.value())}};
}

json header(std::uint64_t id, const char* type) {
    return {{"version", kHostMessageVersion}, {"id", id}, {"type", type}};
}

std::string dump(const json& root) {
    // 不正な UTF-8 の名前があっても出力が壊れないよう、置換して書く。
    return root.dump(-1, ' ', false, json::error_handler_t::replace);
}

}  // namespace

std::string serialize_host_request(const HostRequest& request) {
    return std::visit(
        [&request](const auto& body) {
            using Body = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<Body, HostLoadRequest>) {
                json root = header(request.id, kTypeLoad);
                root["plugin"] = detail::description_to_json(body.description);
                root["memory"] = body.memory_name;
                root["signal"] = body.signal_name;
                return dump(root);
            } else if constexpr (std::is_same_v<Body, HostSaveStateRequest>) {
                return dump(header(request.id, kTypeSaveState));
            } else if constexpr (std::is_same_v<Body, HostRestoreStateRequest>) {
                json root = header(request.id, kTypeRestoreState);
                root["state"] = to_hex(body.state);
                return dump(root);
            } else if constexpr (std::is_same_v<Body, HostOpenEditorRequest>) {
                json root = header(request.id, kTypeOpenEditor);
                root["title"] = body.title;
                return dump(root);
            } else {
                static_assert(std::is_same_v<Body, HostCloseEditorRequest>);
                return dump(header(request.id, kTypeCloseEditor));
            }
        },
        request.body);
}

common::Result<HostRequest, HostMessageError> parse_host_request(std::string_view line) {
    auto parsed = read_header(line);
    if (!parsed) {
        return make_unexpected(parsed.error());
    }
    const auto& [root, head] = parsed.value();
    // 番号 0 は知らせに使うので、依頼には使わない。
    if (head.id == 0) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    if (head.type == kTypeLoad) {
        auto body = read_load(root);
        if (!body) {
            return make_unexpected(body.error());
        }
        return HostRequest{head.id, std::move(body).value()};
    }
    if (head.type == kTypeSaveState) {
        return HostRequest{head.id, HostSaveStateRequest{}};
    }
    if (head.type == kTypeRestoreState) {
        auto state = read_state(root);
        if (!state) {
            return make_unexpected(state.error());
        }
        return HostRequest{head.id, HostRestoreStateRequest{std::move(state).value()}};
    }
    if (head.type == kTypeOpenEditor) {
        auto title = read_string(root, "title", kMaxStringBytes);
        if (!title) {
            return make_unexpected(HostMessageError::kMissingField);
        }
        return HostRequest{head.id, HostOpenEditorRequest{std::move(*title)}};
    }
    if (head.type == kTypeCloseEditor) {
        return HostRequest{head.id, HostCloseEditorRequest{}};
    }
    return make_unexpected(HostMessageError::kInvalidValue);
}

std::string serialize_host_reply(const HostReply& reply) {
    return std::visit(
        [&reply](const auto& body) {
            using Body = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<Body, HostLoadedReply>) {
                json root = header(reply.id, kTypeLoaded);
                root["inputs"] = body.layout.input_channels;
                root["outputs"] = body.layout.output_channels;
                root["latency_samples"] = body.latency_samples;
                return dump(root);
            } else if constexpr (std::is_same_v<Body, HostLoadFailedReply>) {
                json root = header(reply.id, kTypeLoadFailed);
                root["error"] = load_error_name(body.error);
                return dump(root);
            } else if constexpr (std::is_same_v<Body, HostStateReply>) {
                json root = header(reply.id, kTypeState);
                root["state"] = to_hex(body.state);
                return dump(root);
            } else if constexpr (std::is_same_v<Body, HostDoneReply>) {
                return dump(header(reply.id, kTypeDone));
            } else if constexpr (std::is_same_v<Body, HostFailedReply>) {
                return dump(header(reply.id, kTypeFailed));
            } else {
                static_assert(std::is_same_v<Body, HostEditorClosedNotice>);
                return dump(header(0, kTypeEditorClosed));
            }
        },
        reply.body);
}

common::Result<HostReply, HostMessageError> parse_host_reply(std::string_view line) {
    auto parsed = read_header(line);
    if (!parsed) {
        return make_unexpected(parsed.error());
    }
    const auto& [root, head] = parsed.value();
    if (head.type == kTypeEditorClosed) {
        return HostReply{0, HostEditorClosedNotice{}};
    }
    // 知らせ以外は依頼への返事なので、番号が要る。
    if (head.id == 0) {
        return make_unexpected(HostMessageError::kInvalidValue);
    }
    if (head.type == kTypeLoaded) {
        auto body = read_loaded(root);
        if (!body) {
            return make_unexpected(body.error());
        }
        return HostReply{head.id, std::move(body).value()};
    }
    if (head.type == kTypeLoadFailed) {
        const auto name = read_string(root, "error", kMaxStringBytes);
        if (!name) {
            return make_unexpected(HostMessageError::kMissingField);
        }
        const auto error = load_error_from_name(*name);
        if (!error) {
            return make_unexpected(HostMessageError::kInvalidValue);
        }
        return HostReply{head.id, HostLoadFailedReply{*error}};
    }
    if (head.type == kTypeState) {
        auto state = read_state(root);
        if (!state) {
            return make_unexpected(state.error());
        }
        return HostReply{head.id, HostStateReply{std::move(state).value()}};
    }
    if (head.type == kTypeDone) {
        return HostReply{head.id, HostDoneReply{}};
    }
    if (head.type == kTypeFailed) {
        return HostReply{head.id, HostFailedReply{}};
    }
    return make_unexpected(HostMessageError::kInvalidValue);
}

}  // namespace vocroz::plugin_host
