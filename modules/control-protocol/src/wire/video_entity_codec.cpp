// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の状態の DTO と JSON の変換の実装。

#include "wire/video_entity_codec.h"

#include <cstdint>
#include <limits>
#include <string>

#include "vocroz/control_protocol/constants.h"

#include "wire/entity_codec.h"
#include "wire/field_rules.h"
#include "wire/json_values.h"
#include "wire/object_reader.h"

namespace vocroz::control_protocol::wire {
namespace {

// キャンバスの幅、高さ、フレームレートを読む。選べる組み合わせかは video のドメインが判断する。
std::uint32_t read_dimension(ObjectReader& r, std::string_view key) {
    const std::uint64_t value = r.counter(key);
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        r.fail(DecodeErrorCode::kOutOfRange, key);
        return 0;
    }
    return static_cast<std::uint32_t>(value);
}

double read_coordinate(ObjectReader& r, std::string_view key) {
    return r.number(key, -kMaxVideoLayerCoordinate, kMaxVideoLayerCoordinate);
}

double read_ratio(ObjectReader& r, std::string_view key) {
    return r.number(key, 0.0, 1.0);
}

}  // namespace

nlohmann::json write_json(const VideoCanvas& canvas) {
    return {{"width", canvas.width}, {"height", canvas.height}, {"fps", canvas.fps}};
}

common::Result<VideoCanvas, DecodeError> read_video_canvas(const nlohmann::json& value) {
    return read_object<VideoCanvas>(value, [](ObjectReader& r) {
        VideoCanvas canvas;
        canvas.width = read_dimension(r, "width");
        canvas.height = read_dimension(r, "height");
        canvas.fps = read_dimension(r, "fps");
        return canvas;
    });
}

nlohmann::json write_json(const VideoSourceConfig& config) {
    return {
        {"name", config.name},
        {"kind", enum_json(config.kind)},
        {"path", config.path},
        {"window_executable", config.window_executable},
        {"window_title", config.window_title},
        {"display_device", config.display_device},
        {"capture_cursor", config.capture_cursor},
    };
}

common::Result<VideoSourceConfig, DecodeError> read_video_source_config(
    const nlohmann::json& value) {
    return read_object<VideoSourceConfig>(value, [](ObjectReader& r) {
        VideoSourceConfig config;
        config.name = r.text("name", kTextRule);
        config.kind = r.enumeration<VideoSourceKind>("kind");
        config.path = r.text("path", kTextRule);
        config.window_executable = r.text("window_executable", kTextRule);
        config.window_title = r.text("window_title", kTextRule);
        config.display_device = r.text("display_device", kTextRule);
        config.capture_cursor = r.boolean("capture_cursor");
        return config;
    });
}

nlohmann::json write_json(const VideoSource& source) {
    return {
        {"entity_id", source.entity_id},
        {"revision", source.revision},
        {"config", write_json(source.config)},
        {"status", enum_json(source.status)},
    };
}

common::Result<VideoSource, DecodeError> read_video_source(const nlohmann::json& value) {
    return read_object<VideoSource>(value, [](ObjectReader& r) {
        VideoSource source;
        source.entity_id = r.text("entity_id", kIdentifierRule);
        source.revision = r.counter("revision");
        source.config = r.nested<VideoSourceConfig>("config", read_video_source_config);
        source.status = r.enumeration<VideoSourceStatus>("status");
        return source;
    });
}

nlohmann::json write_json(const VideoLayerGeometry& geometry) {
    return {
        {"x", geometry.x},
        {"y", geometry.y},
        {"width", geometry.width},
        {"height", geometry.height},
        {"crop_left", geometry.crop_left},
        {"crop_top", geometry.crop_top},
        {"crop_right", geometry.crop_right},
        {"crop_bottom", geometry.crop_bottom},
        {"opacity", geometry.opacity},
    };
}

common::Result<VideoLayerGeometry, DecodeError> read_video_layer_geometry(
    const nlohmann::json& value) {
    return read_object<VideoLayerGeometry>(value, [](ObjectReader& r) {
        VideoLayerGeometry geometry;
        geometry.x = read_coordinate(r, "x");
        geometry.y = read_coordinate(r, "y");
        geometry.width = read_coordinate(r, "width");
        geometry.height = read_coordinate(r, "height");
        geometry.crop_left = read_ratio(r, "crop_left");
        geometry.crop_top = read_ratio(r, "crop_top");
        geometry.crop_right = read_ratio(r, "crop_right");
        geometry.crop_bottom = read_ratio(r, "crop_bottom");
        geometry.opacity = read_ratio(r, "opacity");
        return geometry;
    });
}

nlohmann::json write_json(const VideoLayer& layer) {
    return {
        {"layer_id", layer.layer_id},
        {"source_id", layer.source_id},
        {"geometry", write_json(layer.geometry)},
    };
}

common::Result<VideoLayer, DecodeError> read_video_layer(const nlohmann::json& value) {
    return read_object<VideoLayer>(value, [](ObjectReader& r) {
        VideoLayer layer;
        layer.layer_id = r.text("layer_id", kIdentifierRule);
        layer.source_id = r.text("source_id", kIdentifierRule);
        layer.geometry = r.nested<VideoLayerGeometry>("geometry", read_video_layer_geometry);
        return layer;
    });
}

nlohmann::json write_json(const VideoSceneConfig& config) {
    auto layers = nlohmann::json::array();
    for (const auto& layer : config.layers) {
        layers.push_back(write_json(layer));
    }
    return {{"name", config.name}, {"layers", std::move(layers)}};
}

common::Result<VideoSceneConfig, DecodeError> read_video_scene_config(const nlohmann::json& value) {
    return read_object<VideoSceneConfig>(value, [](ObjectReader& r) {
        VideoSceneConfig config;
        config.name = r.text("name", kTextRule);
        config.layers = r.list<VideoLayer>("layers", read_video_layer);
        return config;
    });
}

nlohmann::json write_json(const VideoScene& scene) {
    return {
        {"entity_id", scene.entity_id},
        {"revision", scene.revision},
        {"config", write_json(scene.config)},
    };
}

common::Result<VideoScene, DecodeError> read_video_scene(const nlohmann::json& value) {
    return read_object<VideoScene>(value, [](ObjectReader& r) {
        VideoScene scene;
        scene.entity_id = r.text("entity_id", kIdentifierRule);
        scene.revision = r.counter("revision");
        scene.config = r.nested<VideoSceneConfig>("config", read_video_scene_config);
        return scene;
    });
}

nlohmann::json write_json(const VideoInfo& video) {
    return {
        {"entity_id", video.entity_id},
        {"revision", video.revision},
        {"canvas", write_json(video.canvas)},
        {"program_scene_id", nullable(video.program_scene_id)},
        {"source_ids", video.source_ids},
        {"scene_ids", video.scene_ids},
    };
}

common::Result<VideoInfo, DecodeError> read_video_info(const nlohmann::json& value) {
    return read_object<VideoInfo>(value, [](ObjectReader& r) {
        VideoInfo video;
        video.entity_id = r.text("entity_id", kIdentifierRule);
        video.revision = r.counter("revision");
        video.canvas = r.nested<VideoCanvas>("canvas", read_video_canvas);
        video.program_scene_id = r.nullable_text("program_scene_id", kIdentifierRule);
        video.source_ids = r.list<std::string>("source_ids", read_identifier);
        video.scene_ids = r.list<std::string>("scene_ids", read_identifier);
        return video;
    });
}

nlohmann::json write_json(const VideoRecorder& recorder) {
    return {
        {"entity_id", recorder.entity_id},
        {"revision", recorder.revision},
        {"state", enum_json(recorder.state)},
        {"take", nullable(recorder.take)},
        {"last_result", enum_json(recorder.last_result)},
    };
}

common::Result<VideoRecorder, DecodeError> read_video_recorder(const nlohmann::json& value) {
    return read_object<VideoRecorder>(value, [](ObjectReader& r) {
        VideoRecorder recorder;
        recorder.entity_id = r.text("entity_id", kIdentifierRule);
        recorder.revision = r.counter("revision");
        recorder.state = r.enumeration<VideoRecorderState>("state");
        // テイクの名前は音声の録音と同じ規則（テイクのフォルダの名前）。
        recorder.take = r.nullable_text("take", kFileNameRule);
        recorder.last_result = r.nullable_enumeration<VideoRecorderResult>("last_result");
        return recorder;
    });
}

nlohmann::json write_json(const VideoOutputConfig& config) {
    return {
        {"host", config.host},
        {"port", config.port},
        {"latency_ms", config.latency_ms},
        {"key_length", enum_json(config.key_length)},
        {"stream_id", config.stream_id},
    };
}

common::Result<VideoOutputConfig, DecodeError> read_video_output_config(
    const nlohmann::json& value) {
    return read_object<VideoOutputConfig>(value, [](ObjectReader& r) {
        VideoOutputConfig config;
        config.host = r.text("host", kVideoOutputHostRule);
        const std::uint64_t port = r.counter("port");
        if (port < 1 || port > std::numeric_limits<std::uint16_t>::max()) {
            r.fail(DecodeErrorCode::kOutOfRange, "port");
        } else {
            config.port = static_cast<std::uint16_t>(port);
        }
        const std::uint64_t latency = r.counter("latency_ms");
        if (latency < kMinVideoOutputLatencyMs || latency > kMaxVideoOutputLatencyMs) {
            r.fail(DecodeErrorCode::kOutOfRange, "latency_ms");
        } else {
            config.latency_ms = static_cast<std::uint32_t>(latency);
        }
        config.key_length = r.enumeration<VideoOutputKeyLength>("key_length");
        config.stream_id = r.text("stream_id", kStreamIdRule);
        return config;
    });
}

nlohmann::json write_json(const VideoOutput& output) {
    return {
        {"entity_id", output.entity_id},
        {"revision", output.revision},
        {"config", write_json(output.config)},
        {"passphrase_configured", output.passphrase_configured},
        {"state", enum_json(output.state)},
        {"last_result", enum_json(output.last_result)},
    };
}

common::Result<VideoOutput, DecodeError> read_video_output(const nlohmann::json& value) {
    return read_object<VideoOutput>(value, [](ObjectReader& r) {
        VideoOutput output;
        output.entity_id = r.text("entity_id", kIdentifierRule);
        output.revision = r.counter("revision");
        output.config = r.nested<VideoOutputConfig>("config", read_video_output_config);
        output.passphrase_configured = r.boolean("passphrase_configured");
        output.state = r.enumeration<VideoOutputState>("state");
        output.last_result = r.nullable_enumeration<VideoOutputResult>("last_result");
        return output;
    });
}

}  // namespace vocroz::control_protocol::wire
