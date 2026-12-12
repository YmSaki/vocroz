// SPDX-License-Identifier: AGPL-3.0-only
//
// 音声グラフのプラグインノードが処理を呼び出すポート。
// VST3 のエフェクト（B4）と VSTi（B5）を、plugin-host が JUCE で実装する。
// 置き場所は docs/adr/0009-beta-module-layout.md で決めた。
// グラフ自体は audio-core が持つので、JUCE の AudioProcessorGraph は使わない。
// プラグイン 1 つをグラフの 1 ノードとして、このポート越しに呼ぶ。
// プラグインノードの規則は docs/adr/0024-plugin-node-and-pdc.md に書いた。
#pragma once

#include <cstddef>
#include <span>

#include "vocroz/audio_core/midi_event.h"
#include "vocroz/audio_core/realtime.h"

namespace vocroz::audio_core {

/// プラグインの入出力のチャンネル数。
struct PluginBusLayout {
    /// 入力のチャンネル数（0〜2）。0 は音声入力を持たないプラグイン（VSTi）。
    std::size_t input_channels = 2;
    /// 出力のチャンネル数（1〜2）。
    std::size_t output_channels = 2;
};

/// 1 ブロックぶんの処理の引数。
struct PluginProcessContext {
    /// 処理するバッファ（その場で書き換える）。チャンネル数は入力と出力の多い方。
    /// 先頭の input_channels 本に入力が入っていて、残りは 0 で埋めてある。
    /// 処理後は先頭の output_channels 本を出力として読む。
    std::span<float* const> channels;
    /// 処理するサンプル数（kBlockSize 以下）。
    std::size_t frames = 0;
    /// このブロックの MIDI イベント（sample_offset の昇順、frames 未満）。MIDI の経路
    /// （GraphDescription::midi_connections）がつながっていないプラグインには空の範囲を渡す。
    std::span<const MidiEvent> midi;
};

/// process() の結果。kOk 以外はどれも失敗で、グラフはこのノードの出力を無音にし、グラフを
/// 差し替えるまで以降のブロックも無音にする。失敗の区分は失敗の印（PluginFault）に残し、
/// オペレーターに理由を知らせるのに使う（docs/adr/0063-plugin-out-of-process.md）。
enum class PluginProcessStatus {
    kOk,  ///< 処理した
    /// プラグインが処理できなかった（プラグインの例外、内部のエラー、出力の NaN など）。
    kFailed,
    /// アウトオブプロセスのプラグインのホストのプロセスが終わった（クラッシュか強制終了）。
    kHostLost,
    /// アウトオブプロセスのプラグインのホストが、期限までに結果を返さない状態が続いた（停止）。
    kNotResponding,
};

/// グラフの 1 ノードとして処理するプラグイン。
/// 実装は、グラフに渡す前に処理の準備を済ませておく。
/// 準備には kSampleRate、kBlockSize、layout() のチャンネル数を使う。
/// グラフには std::shared_ptr で渡す。
/// 古いグラフはオーディオスレッド外で破棄されるので、最後の参照もオーディオスレッド外で外れる。
class PluginProcessor {
public:
    virtual ~PluginProcessor() = default;

    /// 入出力のチャンネル数を返す。グラフの記述（NodeSpec::make_plugin()）を作るときに読む。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    [[nodiscard]] virtual PluginBusLayout layout() const noexcept = 0;

    /// プラグインが報告する処理の遅延（サンプル、kSampleRate での値）を返す。
    /// プラグイン遅延補正（PDC）は、グラフの記述を作った時点のこの値で計算する。値が変わったら、
    /// 呼び出し側（session）がグラフを記述し直して適用する。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    [[nodiscard]] virtual std::size_t latency_samples() const noexcept = 0;

    /// 1 ブロックを処理する。
    /// @param context 処理するバッファ、サンプル数、MIDI イベント
    /// @return 処理の結果。kFailed なら、グラフはこのノードの出力を無音にする
    /// エラー時の振る舞い: 例外を送出しない。実装はプラグインの例外を捕まえて kFailed を返す。
    /// スレッド安全性: オーディオスレッドから呼び出し可能。実装は第 9 節のリアルタイム制約に従う。
    [[nodiscard]] virtual PluginProcessStatus process(const PluginProcessContext& context) noexcept
        VOCROZ_NONBLOCKING = 0;
};

}  // namespace vocroz::audio_core
