// SPDX-License-Identifier: AGPL-3.0-only
//
// BadPluginProcessor（bad_plugin_processor.h）の実装と、JUCE のプラグインの入口。

#include "bad_plugin_processor.h"

#include <algorithm>
#include <memory>

#include "bad_plugin_faults.h"
#include "bundle_config.h"

namespace vocroz::tools {
namespace {

// addParameter() で加える順の番号。
constexpr int kLatencyParameterIndex = 1;

// パラメーター「process」の選択肢の番号。コンストラクターの選択肢の並びと合わせる。
int to_choice_index(BadPluginProcessMode mode) {
    switch (mode) {
        case BadPluginProcessMode::kNormal:
            return 0;
        case BadPluginProcessMode::kCrash:
            return 1;
        case BadPluginProcessMode::kHang:
            return 2;
    }
    return 0;
}

// DLL が読み込まれた時点で設定を読み、指定があれば落ちる。ホストがプラグインの記述を読むだけで
// AudioProcessor を作らない場合でも、スキャンのヘルパーで確実に落ちる場面を作るため。
[[maybe_unused]] const bool kModuleLoadChecked = [] {
    if (load_bundle_config().load == BadPluginLoadFault::kCrashOnModuleLoad) {
        crash_now();
    }
    return true;
}();

}  // namespace

BadPluginProcessor::BadPluginProcessor(const BadPluginConfig& config)
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      config_(config) {
    switch (config_.load) {
        case BadPluginLoadFault::kCrashInConstructor:
            crash_now();
        case BadPluginLoadFault::kHangInConstructor:
            hang_forever();
        case BadPluginLoadFault::kNone:
        case BadPluginLoadFault::kCrashOnModuleLoad:
        case BadPluginLoadFault::kCrashInPrepare:
            break;
    }
    auto process = std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"process", 1}, "process", juce::StringArray{"normal", "crash", "hang"},
        to_choice_index(config_.process));
    auto latency = std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"latency", 1}, "latency (samples)", 0, kBadPluginMaxLatencySamples,
        config_.latency_samples);
    process_ = process.get();
    latency_ = latency.get();
    addParameter(process.release());
    addParameter(latency.release());
    latency_->addListener(this);
    delay_samples_.store(config_.latency_samples);
    setLatencySamples(config_.latency_samples);
}

BadPluginProcessor::~BadPluginProcessor() {
    latency_->removeListener(this);
}

const juce::String BadPluginProcessor::getName() const {
    return JucePlugin_Name;
}

void BadPluginProcessor::prepareToPlay(double /*sample_rate*/, int /*maximum_block_size*/) {
    if (config_.load == BadPluginLoadFault::kCrashInPrepare) {
        crash_now();
    }
    // 遅延をいつ変えられても確保し直さずに済むよう、上限の長さで確保する。
    const auto channels =
        static_cast<std::size_t>(std::max(getTotalNumInputChannels(), getTotalNumOutputChannels()));
    delay_lines_.assign(
        channels,
        std::vector<float>(static_cast<std::size_t>(kBadPluginMaxLatencySamples) + 1, 0.0F));
    write_index_ = 0;
}

void BadPluginProcessor::releaseResources() {
    delay_lines_.clear();
}

bool BadPluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto output = layouts.getMainOutputChannelSet();
    if (output != juce::AudioChannelSet::mono() && output != juce::AudioChannelSet::stereo()) {
        return false;
    }
    return layouts.getMainInputChannelSet() == output;
}

void BadPluginProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                      juce::MidiBuffer& /*midi*/) {
    const int mode = process_->getIndex();
    if (mode == to_choice_index(BadPluginProcessMode::kCrash)) {
        crash_now();
    }
    if (mode == to_choice_index(BadPluginProcessMode::kHang)) {
        hang_forever();
    }
    if (delay_lines_.empty()) {
        return;
    }
    const auto line_length = delay_lines_.front().size();
    const auto delay = static_cast<std::size_t>(delay_samples_.load(std::memory_order_relaxed));
    const auto channels =
        std::min(static_cast<std::size_t>(buffer.getNumChannels()), delay_lines_.size());
    const auto samples = static_cast<std::size_t>(buffer.getNumSamples());
    for (std::size_t channel = 0; channel < channels; ++channel) {
        auto* data = buffer.getWritePointer(static_cast<int>(channel));
        auto& line = delay_lines_[channel];
        auto write = write_index_;
        for (std::size_t i = 0; i < samples; ++i) {
            line[write] = data[i];
            data[i] = line[(write + line_length - delay) % line_length];
            write = (write + 1) % line_length;
        }
    }
    write_index_ = (write_index_ + samples) % line_length;
}

double BadPluginProcessor::getTailLengthSeconds() const {
    return 0.0;
}

bool BadPluginProcessor::acceptsMidi() const {
    return false;
}

bool BadPluginProcessor::producesMidi() const {
    return false;
}

bool BadPluginProcessor::hasEditor() const {
    return true;
}

juce::AudioProcessorEditor* BadPluginProcessor::createEditor() {
    // 画面を作り込まず、パラメーターの一覧で操作する。
    return new juce::GenericAudioProcessorEditor(*this);
}

int BadPluginProcessor::getNumPrograms() {
    return 1;
}

int BadPluginProcessor::getCurrentProgram() {
    return 0;
}

void BadPluginProcessor::setCurrentProgram(int /*index*/) {}

const juce::String BadPluginProcessor::getProgramName(int /*index*/) {
    return {};
}

void BadPluginProcessor::changeProgramName(int /*index*/, const juce::String& /*name*/) {}

void BadPluginProcessor::getStateInformation(juce::MemoryBlock& data) {
    // 状態は保存しない。「crash」を選んだ状態をホストが保存すると、次の起動で挿した途端に落ち続け、
    // 試験機を戻せなくなるため。初期値はいつも設定ファイルで決める。
    data.reset();
}

void BadPluginProcessor::setStateInformation(const void* /*data*/, int /*size*/) {}

void BadPluginProcessor::parameterValueChanged(int index, float /*value*/) {
    if (index != kLatencyParameterIndex) {
        return;
    }
    // 報告と実際の遅れを常に一致させる。setLatencySamples はホストへの通知を非同期で行う。
    const int latency = latency_->get();
    delay_samples_.store(latency, std::memory_order_relaxed);
    setLatencySamples(latency);
}

void BadPluginProcessor::parameterGestureChanged(int /*index*/, bool /*starting*/) {}

}  // namespace vocroz::tools

// JUCE のプラグインの入口。ホストがインスタンスを作るたびに呼ぶ。
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new vocroz::tools::BadPluginProcessor(vocroz::tools::load_bundle_config());
}
