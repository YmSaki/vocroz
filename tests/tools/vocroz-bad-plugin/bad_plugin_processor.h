// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の VST3（vocroz-bad-plugin）の AudioProcessor。
// 正常なときは報告した遅延の分だけ音を遅らせて素通しし、PDC を確かめられるようにする。
// パラメーター「process」で処理中に落とす、止める。読み込み時の異常はバンドルの設定ファイル
// （bundle_config.h）で切り替える。
#pragma once

#include <atomic>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "bad_plugin_config.h"

namespace vocroz::tools {

/// 試験用の VST3 の本体。入出力はモノラルかステレオで、入力と出力のチャンネル数は同じ。
class BadPluginProcessor final : public juce::AudioProcessor,
                                 private juce::AudioProcessorParameter::Listener {
public:
    /// @param config バンドルの設定ファイルの内容。パラメーターの初期値と読み込み時の異常に使う
    explicit BadPluginProcessor(const BadPluginConfig& config);
    ~BadPluginProcessor() override;

    BadPluginProcessor(const BadPluginProcessor&) = delete;
    BadPluginProcessor& operator=(const BadPluginProcessor&) = delete;
    BadPluginProcessor(BadPluginProcessor&&) = delete;
    BadPluginProcessor& operator=(BadPluginProcessor&&) = delete;

    const juce::String getName() const override;
    void prepareToPlay(double sample_rate, int maximum_block_size) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool hasEditor() const override;
    juce::AudioProcessorEditor* createEditor() override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& name) override;

    void getStateInformation(juce::MemoryBlock& data) override;
    void setStateInformation(const void* data, int size) override;

private:
    void parameterValueChanged(int index, float value) override;
    void parameterGestureChanged(int index, bool starting) override;

    BadPluginConfig config_;
    juce::AudioParameterChoice* process_ = nullptr;  // 所有は AudioProcessor
    juce::AudioParameterInt* latency_ = nullptr;     // 所有は AudioProcessor
    // オーディオスレッドが読む遅延。報告した値と常に同じにし、PDC
    // の結果を音で確かめられるようにする。
    std::atomic<int> delay_samples_{0};
    // チャンネルごとのディレイライン。prepareToPlay で上限の長さを確保し、処理中は確保しない。
    std::vector<std::vector<float>> delay_lines_;
    std::size_t write_index_ = 0;
};

}  // namespace vocroz::tools
