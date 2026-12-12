// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージの JSON の形（link_codec.h の実装）。
// 形の定義はここ 1 か所にし、両方のプロセスが同じコードを使う（AGENTS.md 4.4）。
//
//   {"type":"hello","protocol_version":1}   pa-video → pa-engine
//   {"type":"heartbeat","seq":12}           pa-video → pa-engine
//   {"type":"shutdown"}                     pa-engine → pa-video
//
// 例外は使わない（docs/adr/0010-external-libraries.md）。定義されていないフィールドは拒む。
// 同じビルドの 2 つのプロセスの間なので、余計なフィールドは誤りの兆しとして扱う。

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include <nlohmann/json.hpp>

#include "vocroz/video/link_codec.h"

namespace vocroz::video {
namespace {

using common::make_unexpected;
using Json = nlohmann::json;

constexpr std::string_view kTypeHello = "hello";
constexpr std::string_view kTypeHeartbeat = "heartbeat";
constexpr std::string_view kTypeShutdown = "shutdown";
constexpr std::string_view kFieldType = "type";
constexpr std::string_view kFieldProtocolVersion = "protocol_version";
constexpr std::string_view kFieldSequence = "seq";

// 大きさを確かめてから、オブジェクトとして読む。
common::Result<Json, LinkDecodeError> parse_object(std::string_view text) {
    if (text.size() > kMaxLinkMessageBytes) {
        return make_unexpected(LinkDecodeError::kTooLarge);
    }
    // 第 3 引数 false で、構文の誤りを例外ではなく破棄された値で返させる。
    Json value = Json::parse(text, nullptr, false);
    if (value.is_discarded() || !value.is_object()) {
        return make_unexpected(LinkDecodeError::kMalformed);
    }
    return value;
}

// type 以外のフィールドが names のちょうどそれだけであることを確かめる。
bool has_exactly(const Json& object, std::initializer_list<std::string_view> names) {
    if (object.size() != names.size() + 1) {
        return false;
    }
    for (const std::string_view name : names) {
        if (!object.contains(name)) {
            return false;
        }
    }
    return true;
}

// 符号なし整数のフィールドを読む。負の数、小数、範囲外は拒む。
template <typename T>
common::Result<T, LinkDecodeError> read_unsigned(const Json& object, std::string_view name) {
    const auto it = object.find(name);
    if (it == object.end() || !it->is_number_unsigned()) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    const auto value = it->template get<std::uint64_t>();
    if (value > std::numeric_limits<T>::max()) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    return static_cast<T>(value);
}

common::Result<std::string, LinkDecodeError> read_type(const Json& object) {
    const auto it = object.find(kFieldType);
    if (it == object.end() || !it->is_string()) {
        return make_unexpected(LinkDecodeError::kUnknownType);
    }
    return it->get<std::string>();
}

std::string dump(const Json& value) {
    return value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace

std::string encode_video_to_engine(const VideoToEngineMessage& message) {
    Json out = Json::object();
    std::visit(
        [&out](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, VideoHello>) {
                out[kFieldType] = kTypeHello;
                out[kFieldProtocolVersion] = m.protocol_version;
            } else {
                static_assert(std::is_same_v<T, VideoHeartbeat>);
                out[kFieldType] = kTypeHeartbeat;
                out[kFieldSequence] = m.sequence;
            }
        },
        message);
    return dump(out);
}

common::Result<VideoToEngineMessage, LinkDecodeError> decode_video_to_engine(
    std::string_view text) {
    auto object = parse_object(text);
    if (!object) {
        return make_unexpected(object.error());
    }
    const auto type = read_type(object.value());
    if (!type) {
        return make_unexpected(type.error());
    }
    if (type.value() == kTypeHello) {
        if (!has_exactly(object.value(), {kFieldProtocolVersion})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        const auto version = read_unsigned<std::uint32_t>(object.value(), kFieldProtocolVersion);
        if (!version) {
            return make_unexpected(version.error());
        }
        return VideoToEngineMessage{VideoHello{version.value()}};
    }
    if (type.value() == kTypeHeartbeat) {
        if (!has_exactly(object.value(), {kFieldSequence})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        const auto sequence = read_unsigned<std::uint64_t>(object.value(), kFieldSequence);
        if (!sequence) {
            return make_unexpected(sequence.error());
        }
        return VideoToEngineMessage{VideoHeartbeat{sequence.value()}};
    }
    return make_unexpected(LinkDecodeError::kUnknownType);
}

std::string encode_engine_to_video(const EngineToVideoMessage& message) {
    Json out = Json::object();
    std::visit(
        [&out](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            static_assert(std::is_same_v<T, VideoShutdown>);
            out[kFieldType] = kTypeShutdown;
        },
        message);
    return dump(out);
}

common::Result<EngineToVideoMessage, LinkDecodeError> decode_engine_to_video(
    std::string_view text) {
    auto object = parse_object(text);
    if (!object) {
        return make_unexpected(object.error());
    }
    const auto type = read_type(object.value());
    if (!type) {
        return make_unexpected(type.error());
    }
    if (type.value() == kTypeShutdown) {
        if (!has_exactly(object.value(), {})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        return EngineToVideoMessage{VideoShutdown{}};
    }
    return make_unexpected(LinkDecodeError::kUnknownType);
}

}  // namespace vocroz::video
