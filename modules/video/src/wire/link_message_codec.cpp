// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージの JSON の形（link_codec.h の実装）。
// 形の定義はここ 1 か所にし、両方のプロセスが同じコードを使う（AGENTS.md 4.4）。
//
//   {"type":"hello","protocol_version":2}                    pa-video → pa-engine
//   {"type":"heartbeat","seq":12}                            pa-video → pa-engine
//   {"type":"source_status","source_id":"src-a","event":"lost"}
//                                                            pa-video → pa-engine
//   {"type":"preview","jpeg":"<Base64>"}                     pa-video → pa-engine
//   {"type":"shutdown"}                                      pa-engine → pa-video
//   {"type":"set_preview","enabled":true}                    pa-engine → pa-video
//   {"type":"state",                                         pa-engine → pa-video
//    "canvas":{"width":1920,"height":1080,"fps":30},
//    "sources":[{"id":"src-a","kind":"window","path":"","window_executable":"obs64.exe",
//                "window_title":"OBS","display_device":"","capture_cursor":false}],
//    "program":null | {"id":"scene-a","layers":[{"id":"layer-1","source_id":"src-a",
//                "x":0,"y":0,"width":1,"height":1,"crop_left":0,"crop_top":0,
//                "crop_right":0,"crop_bottom":0,"opacity":1}]},
//    "media_folder":"C:\\Users\\a\\Music\\VOCROZ"}
//
// 例外は使わない（docs/adr/0010-external-libraries.md）。定義されていないフィールドは拒む。
// 同じビルドの 2 つのプロセスの間なので、余計なフィールドは誤りの兆しとして扱う。
// 番組の状態は、VideoProduction と同じ規則（production_rules）で検証してから受け取る。
// pa-video の合成（plan_composition）は検証済みの値を前提にするため。

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include <nlohmann/json.hpp>

#include "vocroz/video/constants.h"
#include "vocroz/video/link_codec.h"

#include "detail/base64_utils.h"
#include "production_rules.h"

namespace vocroz::video {
namespace {

using common::make_unexpected;
using Json = nlohmann::json;
template <typename T>
using Decoded = common::Result<T, LinkDecodeError>;

constexpr std::string_view kTypeHello = "hello";
constexpr std::string_view kTypeHeartbeat = "heartbeat";
constexpr std::string_view kTypeSourceStatus = "source_status";
constexpr std::string_view kTypePreview = "preview";
constexpr std::string_view kTypeShutdown = "shutdown";
constexpr std::string_view kTypeSetPreview = "set_preview";
constexpr std::string_view kTypeState = "state";
constexpr std::string_view kFieldType = "type";
constexpr std::string_view kFieldProtocolVersion = "protocol_version";
constexpr std::string_view kFieldSequence = "seq";
constexpr std::string_view kFieldSourceId = "source_id";
constexpr std::string_view kFieldEvent = "event";
constexpr std::string_view kFieldJpeg = "jpeg";
constexpr std::string_view kFieldEnabled = "enabled";
constexpr std::string_view kFieldCanvas = "canvas";
constexpr std::string_view kFieldSources = "sources";
constexpr std::string_view kFieldProgram = "program";
constexpr std::string_view kFieldId = "id";
constexpr std::string_view kFieldLayers = "layers";
constexpr std::string_view kFieldWidth = "width";
constexpr std::string_view kFieldHeight = "height";
constexpr std::string_view kFieldFps = "fps";
constexpr std::string_view kFieldKind = "kind";
constexpr std::string_view kFieldPath = "path";
constexpr std::string_view kFieldMediaFolder = "media_folder";
constexpr std::string_view kFieldWindowExecutable = "window_executable";
constexpr std::string_view kFieldWindowTitle = "window_title";
constexpr std::string_view kFieldDisplayDevice = "display_device";
constexpr std::string_view kFieldCaptureCursor = "capture_cursor";
constexpr std::string_view kFieldX = "x";
constexpr std::string_view kFieldY = "y";
constexpr std::string_view kFieldCropLeft = "crop_left";
constexpr std::string_view kFieldCropTop = "crop_top";
constexpr std::string_view kFieldCropRight = "crop_right";
constexpr std::string_view kFieldCropBottom = "crop_bottom";
constexpr std::string_view kFieldOpacity = "opacity";

// 列挙子の名前（UI とのメッセージの正規名と同じ小文字の綴り）。
constexpr std::string_view kKindStillImage = "still_image";
constexpr std::string_view kKindWindow = "window";
constexpr std::string_view kKindDisplay = "display";
constexpr std::string_view kEventAcquired = "acquired";
constexpr std::string_view kEventLost = "lost";
constexpr std::string_view kEventUnsupported = "unsupported";

// 大きさを確かめてから、オブジェクトとして読む。
Decoded<Json> parse_object(std::string_view text) {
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

// オブジェクトのフィールドが names のちょうどそれだけであることを確かめる。
// with_type が true なら type も数に含める（メッセージの最上位のオブジェクト）。
bool has_exactly(const Json& object, std::initializer_list<std::string_view> names,
                 bool with_type = true) {
    if (!object.is_object() || object.size() != names.size() + (with_type ? 1U : 0U)) {
        return false;
    }
    return std::all_of(names.begin(), names.end(),
                       [&object](std::string_view name) { return object.contains(name); });
}

// 符号なし整数のフィールドを読む。負の数、小数、範囲外は拒む。
template <typename T>
Decoded<T> read_unsigned(const Json& object, std::string_view name) {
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

std::optional<std::string> read_string(const Json& object, std::string_view name) {
    const auto it = object.find(name);
    if (it == object.end() || !it->is_string()) {
        return std::nullopt;
    }
    return it->get<std::string>();
}

std::optional<double> read_number(const Json& object, std::string_view name) {
    const auto it = object.find(name);
    if (it == object.end() || !it->is_number()) {
        return std::nullopt;
    }
    return it->get<double>();
}

std::optional<bool> read_bool(const Json& object, std::string_view name) {
    const auto it = object.find(name);
    if (it == object.end() || !it->is_boolean()) {
        return std::nullopt;
    }
    return it->get<bool>();
}

Decoded<std::string> read_type(const Json& object) {
    const auto type = read_string(object, kFieldType);
    if (!type) {
        return make_unexpected(LinkDecodeError::kUnknownType);
    }
    return *type;
}

std::string dump(const Json& value) {
    return value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

// --- 列挙子 ---

std::string_view kind_name(VideoSourceKind kind) noexcept {
    switch (kind) {
        case VideoSourceKind::kStillImage:
            return kKindStillImage;
        case VideoSourceKind::kWindow:
            return kKindWindow;
        case VideoSourceKind::kDisplay:
            return kKindDisplay;
    }
    return kKindStillImage;
}

std::optional<VideoSourceKind> parse_kind(std::string_view name) noexcept {
    if (name == kKindStillImage) {
        return VideoSourceKind::kStillImage;
    }
    if (name == kKindWindow) {
        return VideoSourceKind::kWindow;
    }
    if (name == kKindDisplay) {
        return VideoSourceKind::kDisplay;
    }
    return std::nullopt;
}

// pa-video が送るイベントの名前。kReset は送らないので名前を持たない。
std::string_view event_name(SourceStatusEvent event) noexcept {
    switch (event) {
        case SourceStatusEvent::kAcquired:
            return kEventAcquired;
        case SourceStatusEvent::kLost:
            return kEventLost;
        case SourceStatusEvent::kUnsupported:
            return kEventUnsupported;
        case SourceStatusEvent::kReset:
            // 送らない値。受け手で拒まれる名前にして、誤って送っても状態を変えさせない。
            return "reset";
    }
    return "reset";
}

std::optional<SourceStatusEvent> parse_event(std::string_view name) noexcept {
    if (name == kEventAcquired) {
        return SourceStatusEvent::kAcquired;
    }
    if (name == kEventLost) {
        return SourceStatusEvent::kLost;
    }
    if (name == kEventUnsupported) {
        return SourceStatusEvent::kUnsupported;
    }
    return std::nullopt;
}

// --- 番組の状態 ---

Json write_canvas(const VideoCanvas& canvas) {
    Json out = Json::object();
    out[kFieldWidth] = canvas.width;
    out[kFieldHeight] = canvas.height;
    out[kFieldFps] = canvas.fps;
    return out;
}

std::optional<VideoCanvas> read_canvas(const Json& object) {
    if (!has_exactly(object, {kFieldWidth, kFieldHeight, kFieldFps}, false)) {
        return std::nullopt;
    }
    const auto width = read_unsigned<std::uint32_t>(object, kFieldWidth);
    const auto height = read_unsigned<std::uint32_t>(object, kFieldHeight);
    const auto fps = read_unsigned<std::uint32_t>(object, kFieldFps);
    if (!width || !height || !fps) {
        return std::nullopt;
    }
    const VideoCanvas canvas{width.value(), height.value(), fps.value()};
    if (!is_supported_canvas(canvas)) {
        return std::nullopt;
    }
    return canvas;
}

Json write_source(const VideoSource& source) {
    Json out = Json::object();
    out[kFieldId] = source.id;
    out[kFieldKind] = kind_name(source.kind);
    out[kFieldPath] = source.still_image_path;
    out[kFieldWindowExecutable] = source.window_executable;
    out[kFieldWindowTitle] = source.window_title;
    out[kFieldDisplayDevice] = source.display_device;
    out[kFieldCaptureCursor] = source.capture_cursor;
    return out;
}

std::optional<VideoSource> read_source(const Json& object) {
    if (!has_exactly(object,
                     {kFieldId, kFieldKind, kFieldPath, kFieldWindowExecutable, kFieldWindowTitle,
                      kFieldDisplayDevice, kFieldCaptureCursor},
                     false)) {
        return std::nullopt;
    }
    VideoSource source;
    const auto id = read_string(object, kFieldId);
    const auto kind_text = read_string(object, kFieldKind);
    const auto kind = kind_text ? parse_kind(*kind_text) : std::nullopt;
    const auto path = read_string(object, kFieldPath);
    const auto executable = read_string(object, kFieldWindowExecutable);
    const auto title = read_string(object, kFieldWindowTitle);
    const auto device = read_string(object, kFieldDisplayDevice);
    const auto cursor = read_bool(object, kFieldCaptureCursor);
    if (!id || !kind || !path || !executable || !title || !device || !cursor) {
        return std::nullopt;
    }
    source.id = *id;
    source.kind = *kind;
    source.still_image_path = *path;
    source.window_executable = *executable;
    source.window_title = *title;
    source.display_device = *device;
    source.capture_cursor = *cursor;
    if (!is_valid_source(source)) {
        return std::nullopt;
    }
    return source;
}

Json write_layer(const VideoLayer& layer) {
    const LayerGeometry& g = layer.geometry;
    Json out = Json::object();
    out[kFieldId] = layer.id;
    out[kFieldSourceId] = layer.source_id;
    out[kFieldX] = g.rect.x;
    out[kFieldY] = g.rect.y;
    out[kFieldWidth] = g.rect.width;
    out[kFieldHeight] = g.rect.height;
    out[kFieldCropLeft] = g.crop.left;
    out[kFieldCropTop] = g.crop.top;
    out[kFieldCropRight] = g.crop.right;
    out[kFieldCropBottom] = g.crop.bottom;
    out[kFieldOpacity] = g.opacity;
    return out;
}

std::optional<VideoLayer> read_layer(const Json& object) {
    if (!has_exactly(
            object,
            {kFieldId, kFieldSourceId, kFieldX, kFieldY, kFieldWidth, kFieldHeight, kFieldCropLeft,
             kFieldCropTop, kFieldCropRight, kFieldCropBottom, kFieldOpacity},
            false)) {
        return std::nullopt;
    }
    const auto id = read_string(object, kFieldId);
    const auto source_id = read_string(object, kFieldSourceId);
    const auto x = read_number(object, kFieldX);
    const auto y = read_number(object, kFieldY);
    const auto width = read_number(object, kFieldWidth);
    const auto height = read_number(object, kFieldHeight);
    const auto crop_left = read_number(object, kFieldCropLeft);
    const auto crop_top = read_number(object, kFieldCropTop);
    const auto crop_right = read_number(object, kFieldCropRight);
    const auto crop_bottom = read_number(object, kFieldCropBottom);
    const auto opacity = read_number(object, kFieldOpacity);
    if (!id || !source_id || !x || !y || !width || !height || !crop_left || !crop_top ||
        !crop_right || !crop_bottom || !opacity) {
        return std::nullopt;
    }
    VideoLayer layer{
        *id, *source_id,
        LayerGeometry{Rect{*x, *y, *width, *height},
                      CropInsets{*crop_left, *crop_top, *crop_right, *crop_bottom}, *opacity}};
    if (!is_valid_id(layer.id, kVideoLayerIdPrefix) ||
        !is_valid_id(layer.source_id, kVideoSourceIdPrefix) || !is_valid_geometry(layer.geometry)) {
        return std::nullopt;
    }
    return layer;
}

Json write_program(const std::optional<VideoScene>& program) {
    if (!program) {
        return nullptr;
    }
    Json layers = Json::array();
    for (const auto& layer : program->layers) {
        layers.push_back(write_layer(layer));
    }
    Json out = Json::object();
    out[kFieldId] = program->id;
    out[kFieldLayers] = std::move(layers);
    return out;
}

// 番組のシーンを読む。レイヤーの描くソースが sources にあること、レイヤーの ID が重ならないことも
// 確かめる。
Decoded<std::optional<VideoScene>> read_program(const Json& value,
                                                const std::vector<VideoSource>& sources) {
    if (value.is_null()) {
        return std::optional<VideoScene>{};
    }
    if (!has_exactly(value, {kFieldId, kFieldLayers}, false)) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    const auto id = read_string(value, kFieldId);
    const auto& layers = value.at(kFieldLayers);
    if (!id || !is_valid_id(*id, kVideoSceneIdPrefix) || !layers.is_array() ||
        layers.size() > kMaxVideoLayersPerScene) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    VideoScene scene;
    scene.id = *id;
    std::set<std::string> layer_ids;
    for (const auto& item : layers) {
        auto layer = read_layer(item);
        if (!layer || !layer_ids.insert(layer->id).second ||
            std::none_of(sources.begin(), sources.end(),
                         [&](const VideoSource& s) { return s.id == layer->source_id; })) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        scene.layers.push_back(std::move(*layer));
    }
    return std::optional<VideoScene>{std::move(scene)};
}

Json write_state(const VideoProgramState& state) {
    Json sources = Json::array();
    for (const auto& source : state.sources) {
        sources.push_back(write_source(source));
    }
    Json out = Json::object();
    out[kFieldType] = kTypeState;
    out[kFieldCanvas] = write_canvas(state.canvas);
    out[kFieldSources] = std::move(sources);
    out[kFieldProgram] = write_program(state.program);
    out[kFieldMediaFolder] = state.media_folder;
    return out;
}

Decoded<VideoProgramState> read_state(const Json& object) {
    if (!has_exactly(object, {kFieldCanvas, kFieldSources, kFieldProgram, kFieldMediaFolder})) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    VideoProgramState state;
    auto media_folder = read_string(object, kFieldMediaFolder);
    if (!media_folder || media_folder->size() > kMaxVideoMediaFolderBytes) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    state.media_folder = std::move(*media_folder);
    const auto canvas = read_canvas(object.at(kFieldCanvas));
    const auto& sources = object.at(kFieldSources);
    if (!canvas || !sources.is_array() || sources.size() > kMaxVideoSources) {
        return make_unexpected(LinkDecodeError::kInvalidField);
    }
    state.canvas = *canvas;
    std::set<std::string> source_ids;
    for (const auto& item : sources) {
        auto source = read_source(item);
        if (!source || !source_ids.insert(source->id).second) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        state.sources.push_back(std::move(*source));
    }
    auto program = read_program(object.at(kFieldProgram), state.sources);
    if (!program) {
        return make_unexpected(program.error());
    }
    state.program = std::move(program).value();
    return state;
}

// プレビューの Base64 が正しく、復号した大きさが上限の内であることを確かめる。
bool is_valid_preview(std::string_view jpeg_base64) {
    // 復号の前に長さで弾き、大きな入力の復号にメモリを使わせない。
    constexpr std::size_t kMaxBase64Bytes = (kMaxPreviewJpegBytes + 2) / 3 * 4;
    if (jpeg_base64.empty() || jpeg_base64.size() > kMaxBase64Bytes) {
        return false;
    }
    const auto bytes = detail::decode_base64(jpeg_base64);
    return bytes && !bytes->empty() && bytes->size() <= kMaxPreviewJpegBytes;
}

}  // namespace

VideoPreviewFrame make_preview_frame(std::span<const std::uint8_t> jpeg) {
    return VideoPreviewFrame{detail::encode_base64(jpeg)};
}

std::string encode_video_to_engine(const VideoToEngineMessage& message) {
    Json out = Json::object();
    std::visit(
        [&out](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, VideoHello>) {
                out[kFieldType] = kTypeHello;
                out[kFieldProtocolVersion] = m.protocol_version;
            } else if constexpr (std::is_same_v<T, VideoHeartbeat>) {
                out[kFieldType] = kTypeHeartbeat;
                out[kFieldSequence] = m.sequence;
            } else if constexpr (std::is_same_v<T, VideoSourceReport>) {
                out[kFieldType] = kTypeSourceStatus;
                out[kFieldSourceId] = m.source_id;
                out[kFieldEvent] = event_name(m.event);
            } else {
                static_assert(std::is_same_v<T, VideoPreviewFrame>);
                out[kFieldType] = kTypePreview;
                out[kFieldJpeg] = m.jpeg_base64;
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
    const Json& o = object.value();
    const auto type = read_type(o);
    if (!type) {
        return make_unexpected(type.error());
    }
    if (type.value() == kTypeHello) {
        if (!has_exactly(o, {kFieldProtocolVersion})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        const auto version = read_unsigned<std::uint32_t>(o, kFieldProtocolVersion);
        if (!version) {
            return make_unexpected(version.error());
        }
        return VideoToEngineMessage{VideoHello{version.value()}};
    }
    if (type.value() == kTypeHeartbeat) {
        if (!has_exactly(o, {kFieldSequence})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        const auto sequence = read_unsigned<std::uint64_t>(o, kFieldSequence);
        if (!sequence) {
            return make_unexpected(sequence.error());
        }
        return VideoToEngineMessage{VideoHeartbeat{sequence.value()}};
    }
    if (type.value() == kTypeSourceStatus) {
        const auto source_id = read_string(o, kFieldSourceId);
        const auto event_text = read_string(o, kFieldEvent);
        const auto event = event_text ? parse_event(*event_text) : std::nullopt;
        if (!has_exactly(o, {kFieldSourceId, kFieldEvent}) || !source_id || !event ||
            !is_valid_id(*source_id, kVideoSourceIdPrefix)) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        return VideoToEngineMessage{VideoSourceReport{*source_id, *event}};
    }
    if (type.value() == kTypePreview) {
        auto jpeg = read_string(o, kFieldJpeg);
        if (!has_exactly(o, {kFieldJpeg}) || !jpeg || !is_valid_preview(*jpeg)) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        return VideoToEngineMessage{VideoPreviewFrame{std::move(*jpeg)}};
    }
    return make_unexpected(LinkDecodeError::kUnknownType);
}

std::string encode_engine_to_video(const EngineToVideoMessage& message) {
    Json out = Json::object();
    std::visit(
        [&out](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, VideoShutdown>) {
                out[kFieldType] = kTypeShutdown;
            } else if constexpr (std::is_same_v<T, VideoPreviewRequest>) {
                out[kFieldType] = kTypeSetPreview;
                out[kFieldEnabled] = m.enabled;
            } else {
                static_assert(std::is_same_v<T, VideoStateUpdate>);
                out = write_state(m.state);
            }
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
    const Json& o = object.value();
    const auto type = read_type(o);
    if (!type) {
        return make_unexpected(type.error());
    }
    if (type.value() == kTypeShutdown) {
        if (!has_exactly(o, {})) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        return EngineToVideoMessage{VideoShutdown{}};
    }
    if (type.value() == kTypeSetPreview) {
        const auto enabled = read_bool(o, kFieldEnabled);
        if (!has_exactly(o, {kFieldEnabled}) || !enabled) {
            return make_unexpected(LinkDecodeError::kInvalidField);
        }
        return EngineToVideoMessage{VideoPreviewRequest{*enabled}};
    }
    if (type.value() == kTypeState) {
        auto state = read_state(o);
        if (!state) {
            return make_unexpected(state.error());
        }
        return EngineToVideoMessage{VideoStateUpdate{std::move(state).value()}};
    }
    return make_unexpected(LinkDecodeError::kUnknownType);
}

}  // namespace vocroz::video
