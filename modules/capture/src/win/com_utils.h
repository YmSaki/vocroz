// SPDX-License-Identifier: AGPL-3.0-only
//
// WASAPI の HRESULT の扱い（エラーの原因への分類とログ）。
// COM と Win32 の RAII ラッパーは win32-support
// のものを使う（docs/adr/0047-win32-support-module.md）。 分類の規則とログの接頭辞は device
// と違うので、このモジュールに持つ。
#pragma once

#include <string_view>

#include <windows.h>

#include "vocroz/audio_core/audio_device_error.h"
#include "vocroz/common/ports/logger.h"

namespace vocroz::capture::win {

/// WASAPI の HRESULT を、ポートが返すエラーの原因に分類する。
/// @param hr 失敗した HRESULT
/// @return 原因。分類できなければ kInternal
[[nodiscard]] audio_core::AudioDeviceError to_device_error(HRESULT hr) noexcept;

/// 失敗した HRESULT をログに出す。
/// @param logger  出力先
/// @param level   重要度
/// @param context 何をしていて失敗したか（英語の短い句）
/// @param hr      失敗した HRESULT
/// スレッド安全性: オーディオスレッドのループの外から呼ぶ。
void log_hresult(common::Logger& logger, common::LogLevel level, std::string_view context,
                 HRESULT hr) noexcept;

}  // namespace vocroz::capture::win
