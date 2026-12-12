// SPDX-License-Identifier: AGPL-3.0-only
//
// 状態の正規名（仕様書の名前。JSON に書く名前と同じ）を、メッセージの外で文字列にするための関数。
// 診断レポートに状態を書くときに使う（docs/adr/0061-diagnostic-report-from-ui.md）。
// 名前の対応表は JSON のエンコードと同じもの（src/wire/enum_names.h）を引き、ここには持たない。
// UI の表示には使わない（UI は表示用のラベルを文字列リソースで持つ。AGENTS.md 第 12 節）。
#pragma once

#include <string_view>

#include "vocroz/control_protocol/states.h"

namespace vocroz::control_protocol {

/// セッションの状態の正規名（"IDLE" など）を返す。
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string_view canonical_name(SessionState state) noexcept;

/// 出力デバイスの状態の正規名（"OPEN" など）を返す。
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string_view canonical_name(OutputDeviceState state) noexcept;

/// 子機の状態の正規名（"CONNECTED" など）を返す。
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::string_view canonical_name(ClientState state) noexcept;

}  // namespace vocroz::control_protocol
