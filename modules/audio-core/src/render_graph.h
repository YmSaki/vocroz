// SPDX-License-Identifier: AGPL-3.0-only
//
// オーディオスレッドで処理するレンダーグラフ。
// GraphDescription をオーディオスレッド外で検証し（graph_validator.h）、処理順（トポロジカル順）と
// 各ノードのバッファとディレイラインを事前に確保した形に変換する。構築後は構造を変えない
// （差し替えはスワップで行う）。
#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/audio_core/graph_description.h"
#include "vocroz/audio_core/realtime.h"
#include "vocroz/audio_core/sample_clock.h"
#include "vocroz/common/result.h"

#include "audio_core_constants.h"
#include "delay_line.h"
#include "fader_bank.h"
#include "meter_bank.h"
#include "midi_router.h"
#include "safety_limiter.h"

namespace vocroz::audio_core {

/// 出力ノード 1 つぶんの、1 ブロックの処理結果。
struct OutputBlock {
    std::size_t device_channel = 0;  ///< 書き込む出力デバイスのチャンネルの組の先頭
    const float* left = nullptr;  ///< L チャンネルのサンプル（処理したサンプル数ぶん）
    const float* right = nullptr;  ///< R チャンネルのサンプル（処理したサンプル数ぶん）
};

/// 検証済みで、処理に必要なメモリを確保済みのグラフ。
/// スレッド安全性: build() と破棄はオーディオスレッド外で行う。process()
/// はオーディオスレッドだけが呼ぶ。
class RenderGraph {
public:
    /// 記述を検証してレンダーグラフを構築する。
    /// @param description グラフの記述
    /// @param fader_capacity 使ってよい FaderId の上限（この値未満）
    /// @param meter_capacity 使ってよい MeterId の上限（この値未満）
    /// @return 構築したグラフ。記述が不正なら GraphError
    [[nodiscard]] static common::Result<std::unique_ptr<RenderGraph>, GraphError> build(
        const GraphDescription& description, std::size_t fader_capacity,
        std::size_t meter_capacity);

    RenderGraph(const RenderGraph&) = delete;
    RenderGraph& operator=(const RenderGraph&) = delete;
    RenderGraph(RenderGraph&&) = delete;
    RenderGraph& operator=(RenderGraph&&) = delete;
    ~RenderGraph() = default;

    /// 1 ブロックを処理する。
    /// @param frames 処理するサンプル数（kBlockSize 以下）
    /// @param faders フェーダーの状態
    /// @param meters メーターの状態
    /// @param anchor コールバックの先頭のサンプル位置とカウンターの組（ストリームタップが
    ///               TimedAudioStreamSink に渡す）。カウンターのない構成では std::nullopt
    /// @param midi_clock このブロックのサンプル位置と時刻の対応（MIDI
    /// のタイムスタンプの変換に使う）
    /// @return 出力ノードごとの処理結果（出力ノードがなければ空）。次の process() まで有効
    [[nodiscard]] std::span<const OutputBlock> process(
        std::size_t frames, FaderBank& faders, MeterBank& meters,
        const MidiBlockClock& midi_clock = {},
        const std::optional<SampleClockAnchor>& anchor = std::nullopt) noexcept VOCROZ_NONBLOCKING;

    /// 差し替え前のグラフから、MIDI の発音中のノートを引き継ぐ（MidiRouter::adopt()）。
    /// グラフを取り込んだ直後、最初の process() の前に呼ぶ。
    /// @param previous 差し替え前のグラフ
    /// スレッド安全性: オーディオスレッドから呼び出し可能。
    void adopt_midi_state(const RenderGraph& previous) noexcept VOCROZ_NONBLOCKING;

    /// 差し替え前のグラフから、音声の履歴（手動ディレイ、遅延ノード、結線の遅延補正の
    /// ディレイラインの中身）を引き継ぐ。対応は NodeSpec::history_key で決め、遅延の長さと
    /// チャンネル数が同じものだけを引き継ぐ。バッファを交換するだけで、確保もコピーもしない
    /// （DelayLine::adopt()）。previous には無音のバッファが残るので、これ以降 previous を
    /// 処理に使わない。グラフを取り込んだ直後、最初の process() の前に呼ぶ
    /// （docs/adr/0045-audio-history-carry-over.md）。
    /// @param previous 差し替え前のグラフ
    /// スレッド安全性: オーディオスレッドから呼び出し可能。
    void adopt_audio_history(RenderGraph& previous) noexcept VOCROZ_NONBLOCKING;

private:
    struct Input {
        std::size_t position = 0;      // 送り元のノードの nodes_ 上の位置
        bool pre_fader = false;        // 送り元のフェーダーの前から取り出す
        std::optional<FaderId> level;  // センドレベル
        std::optional<HistoryKey> from_key;  // 送り元の HistoryKey（遅延補正の引き継ぎに使う）
        bool shares_level = false;  // level を別の結線と共有し、ランプを進めずに掛ける
        // プラグイン遅延補正。補正があるときだけ、送り元のチャンネルごとに 1 本ずつ確保する。
        std::vector<DelayLine> compensation;
    };

    struct Node {
        NodeKind kind = NodeKind::kOutput;
        std::optional<HistoryKey> history_key;
        std::shared_ptr<AudioSource> source;
        std::optional<FaderId> fader;
        std::optional<MeterId> meter;
        std::size_t channel_count = 0;        // 出力のチャンネル数（後段が読む数）
        std::size_t input_channel_count = 0;  // 入力の加算で受け取るチャンネル数
        std::size_t buffer_channel_count = 0;  // channels に確保した数（入力と出力の多い方）
        std::array<float*, kStereoChannels> channels{};
        // プリフェーダーのセンドの送り元のときだけ確保する、フェーダーの前の信号。
        std::array<float*, kStereoChannels> pre_fader{};
        // 送り元。遅延ノード以外は自分より前に処理するノードだけを指す。
        std::vector<Input> inputs;
        // kStrip の手動ディレイ（遅延があるときだけ 1 本）と、kDelay のチャンネルごとの遅延。
        std::vector<DelayLine> delays;
        SafetyLimiter limiter;                         // kLimiter のときだけ使う
        std::shared_ptr<PluginProcessor> plugin;       // kPlugin のときだけ使う
        std::shared_ptr<RecordingTrack> recording;     // kRecordTap のときだけ使う
        std::shared_ptr<PlaybackTrack> playback;       // kPlayer のときだけ使う
        std::shared_ptr<AudioSink> sink;               // kReturnTap のときだけ使う
        std::shared_ptr<AudioStreamSink> stream_sink;  // kStreamTap のときだけ使う
        std::shared_ptr<TimedAudioStreamSink> timed_stream_sink;  // kStreamTap のときだけ使う
        // kPlugin の失敗の印（任意）。失敗したら plugin_failed と一緒に立てる。
        std::shared_ptr<PluginFault> plugin_fault;
        // プラグインの処理が失敗したら立て、このグラフを破棄するまで出力を無音にする。
        // オーディオスレッドだけが読み書きする。
        bool plugin_failed = false;
    };

    // HistoryKey から nodes_ 上の位置を二分探索で引くための索引の 1 行。
    struct KeyedNode {
        HistoryKey key;
        std::size_t position = 0;
    };

    RenderGraph() = default;

    void index_history_keys();
    [[nodiscard]] Node* find_keyed(HistoryKey key) noexcept VOCROZ_NONBLOCKING;
    static void adopt_node_history(Node& node, Node& previous) noexcept VOCROZ_NONBLOCKING;

    void mix_inputs(Node& node, std::size_t frames, FaderBank& faders) noexcept VOCROZ_NONBLOCKING;
    void process_node(std::size_t position, std::size_t frames, FaderBank& faders,
                      MeterBank& meters) noexcept VOCROZ_NONBLOCKING;
    static void keep_pre_fader(Node& node, std::size_t frames) noexcept VOCROZ_NONBLOCKING;
    static void push_return(Node& node, std::size_t frames) noexcept VOCROZ_NONBLOCKING;
    static void process_plugin(Node& node, std::size_t frames,
                               std::span<const MidiEvent> midi) noexcept VOCROZ_NONBLOCKING;

    std::vector<float>
        storage_;  // 全ノードのバッファ（channels、pre_fader、scratch_ はこの中を指す）
    std::vector<Node> nodes_;               // 処理順
    std::vector<std::size_t> delay_nodes_;  // 遅延ノードの nodes_ 上の位置
    std::vector<OutputBlock> outputs_;
    // HistoryKey を持つノードの索引（キーの昇順）。同じキーのノードが複数あれば載せない。
    std::vector<KeyedNode> keyed_nodes_;
    MidiRouter midi_;
    // 処理中のブロックの時刻。process() の先頭で決め、ストリームタップが渡す。
    // オーディオスレッドだけが読み書きする。
    StreamBlockTiming block_timing_;
    std::array<float*, kStereoChannels> scratch_{};  // センドレベルを掛けた信号の作業領域
};

}  // namespace vocroz::audio_core
