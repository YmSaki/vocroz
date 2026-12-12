// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の状態の DTO（video_entities.h）と JSON の変換。コマンドとイベントで共通に使う。
// entity_codec が大きくなりすぎないよう、映像の entity はここに分ける。
#pragma once

#include <nlohmann/json.hpp>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/control_protocol/video_entities.h"

namespace vocroz::control_protocol::wire {

[[nodiscard]] nlohmann::json write_json(const VideoCanvas& canvas);
[[nodiscard]] nlohmann::json write_json(const VideoSourceConfig& config);
[[nodiscard]] nlohmann::json write_json(const VideoSource& source);
[[nodiscard]] nlohmann::json write_json(const VideoLayerGeometry& geometry);
[[nodiscard]] nlohmann::json write_json(const VideoLayer& layer);
[[nodiscard]] nlohmann::json write_json(const VideoSceneConfig& config);
[[nodiscard]] nlohmann::json write_json(const VideoScene& scene);
[[nodiscard]] nlohmann::json write_json(const VideoInfo& video);
[[nodiscard]] nlohmann::json write_json(const VideoRecorder& recorder);
[[nodiscard]] nlohmann::json write_json(const VideoOutputConfig& config);
[[nodiscard]] nlohmann::json write_json(const VideoOutput& output);

[[nodiscard]] common::Result<VideoCanvas, DecodeError> read_video_canvas(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoSourceConfig, DecodeError> read_video_source_config(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoSource, DecodeError> read_video_source(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoLayerGeometry, DecodeError> read_video_layer_geometry(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoLayer, DecodeError> read_video_layer(const nlohmann::json& value);
[[nodiscard]] common::Result<VideoSceneConfig, DecodeError> read_video_scene_config(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoScene, DecodeError> read_video_scene(const nlohmann::json& value);
[[nodiscard]] common::Result<VideoInfo, DecodeError> read_video_info(const nlohmann::json& value);
[[nodiscard]] common::Result<VideoRecorder, DecodeError> read_video_recorder(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoOutputConfig, DecodeError> read_video_output_config(
    const nlohmann::json& value);
[[nodiscard]] common::Result<VideoOutput, DecodeError> read_video_output(
    const nlohmann::json& value);

}  // namespace vocroz::control_protocol::wire
