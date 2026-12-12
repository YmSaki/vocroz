// SPDX-License-Identifier: AGPL-3.0-only
//
// H.264 の NAL ユニットの扱い。エンコーダー（Media Foundation の H.264 の MFT）は Annex B
// （開始コードで区切った形）で出すが、MP4 のサンプルは長さを前に付けた形（AVCC）で書き、
// SPS と PPS はサンプルの外（avcC のボックス）に置く（ISO/IEC 14496-15）。その変換をここに集める。
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vocroz::video::detail {

/// NAL ユニットの種類（nal_unit_type）のうち、録画で見分けるもの。
inline constexpr std::uint8_t kNalTypeIdr = 5;
inline constexpr std::uint8_t kNalTypeSps = 7;
inline constexpr std::uint8_t kNalTypePps = 8;
inline constexpr std::uint8_t kNalTypeAccessUnitDelimiter = 9;

/// Annex B のバイト列を NAL ユニットに分ける。開始コード（00 00 01 と 00 00 00 01）の後から、
/// 次の開始コードの前まで（末尾の 0 を除く）を 1 つの NAL ユニットにする。
/// @param annexb Annex B のバイト列
/// @return NAL ユニットの並び（annexb の中を指す）。開始コードがなければ空
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] std::vector<std::span<const std::uint8_t>> split_annexb(
    std::span<const std::uint8_t> annexb);

/// NAL ユニットの種類。
/// @param nal 空でない NAL ユニット
[[nodiscard]] std::uint8_t nal_type(std::span<const std::uint8_t> nal) noexcept;

/// 1 枚のフレームの Annex B から、MP4 のサンプル（4 バイトの長さ + NAL）を作る。SPS、PPS、
/// アクセスユニットの区切りは avcC に置くか不要なので、サンプルには入れない。
/// @param annexb 1 枚のフレームの Annex B
/// @return サンプルのバイト列。NAL ユニットが残らなければ空
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] std::vector<std::uint8_t> annexb_to_sample(std::span<const std::uint8_t> annexb);

/// SPS と PPS の組。
struct ParameterSets {
    std::vector<std::uint8_t> sps;
    std::vector<std::uint8_t> pps;

    friend bool operator==(const ParameterSets&, const ParameterSets&) = default;
};

/// Annex B から最初の SPS と PPS を取り出す。
/// @return 両方があり、SPS がプロファイルとレベルを読める長さ（4 バイト以上）なら組。
///         なければ std::nullopt
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] std::optional<ParameterSets> find_parameter_sets(
    std::span<const std::uint8_t> annexb);

}  // namespace vocroz::video::detail
