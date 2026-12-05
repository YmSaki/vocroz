// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の VST3（vocroz-bad-plugin）の設定ファイルの形式とパーサー。
// 読み込み時の異常はパラメーターでは読み込む前に効かないので、バンドルの中のテキストファイルで切り替える。
// JUCE も OS も使わないので、Linux の CI でも単体テストする。
#pragma once

#include <string>
#include <string_view>
#include <variant>

namespace vocroz::tools {

/// 読み込みのどの段階で異常を起こすか。
enum class BadPluginLoadFault {
    /// 異常を起こさない
    kNone,
    /// DLL が読み込まれた時点（静的初期化）で落ちる。ホストが記述を読むだけでも必ず起きる
    kCrashOnModuleLoad,
    /// AudioProcessor のコンストラクターで落ちる
    kCrashInConstructor,
    /// AudioProcessor のコンストラクターで止まる（戻らない）
    kHangInConstructor,
    /// prepareToPlay で落ちる。スキャンでは呼ばれないので、挿したときにだけ起きる
    kCrashInPrepare,
};

/// 処理（processBlock）の振る舞い。パラメーター「process」の初期値になる。
enum class BadPluginProcessMode {
    /// 報告した遅延の分だけ遅らせて素通しする
    kNormal,
    /// 処理中に落ちる（アクセス違反）
    kCrash,
    /// 処理中に止まる（戻らない）
    kHang,
};

/// 報告できる遅延の上限（サンプル数）。親機のサンプリング周波数 48 kHz の 1 秒で、
/// 親機が補正できる経路の遅延の上限と同じにする（docs/adr/0024-plugin-node-and-pdc.md）。
inline constexpr int kBadPluginMaxLatencySamples = 48'000;

/// 設定ファイルの内容。書かなかった項目は既定値（異常なし、遅延 0）のまま。
struct BadPluginConfig {
    BadPluginLoadFault load = BadPluginLoadFault::kNone;
    BadPluginProcessMode process = BadPluginProcessMode::kNormal;
    /// 報告する遅延（0〜kBadPluginMaxLatencySamples）。パラメーター「latency」の初期値になる
    int latency_samples = 0;

    friend bool operator==(const BadPluginConfig&, const BadPluginConfig&) = default;
};

/// 設定ファイルの誤り。
struct BadPluginConfigError {
    /// 誤りのある行（1 から数える）
    int line = 0;
    /// 誤りの内容（英語。デバッグ出力に出す）
    std::string message;

    friend bool operator==(const BadPluginConfigError&, const BadPluginConfigError&) = default;
};

/// 設定ファイルの本文をパースする。
/// 1 行に `key=value` を 1 つ書く。前後の空白、空行、`#` から行末までのコメントは無視する。
/// キーは `load`（none、crash-on-module-load、crash-in-constructor、hang-in-constructor、
/// crash-in-prepare）、`process`（normal、crash、hang）、`latency`（0〜48000 の整数）。
/// @param text ファイルの本文（UTF-8）
/// @return 設定。知らないキー、値、範囲外の遅延、重複したキーがあれば最初の誤り
/// スレッド安全（状態を持たない）。
[[nodiscard]] std::variant<BadPluginConfig, BadPluginConfigError> parse_bad_plugin_config(
    std::string_view text);

}  // namespace vocroz::tools
