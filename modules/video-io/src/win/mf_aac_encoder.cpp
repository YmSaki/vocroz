// SPDX-License-Identifier: AGPL-3.0-only
//
// mf_aac_encoder.h の実装。

#include "win/mf_aac_encoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include <mfapi.h>
#include <mferror.h>

#include "vocroz/video/constants.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

constexpr std::uint32_t kSampleRate = 48'000;
constexpr std::uint32_t kChannels = 2;
constexpr std::uint32_t kBitsPerSample = 16;
constexpr std::uint32_t kBytesPerFrame = kChannels * kBitsPerSample / 8;
// AAC-LC の 1 フレームのサンプル数。
constexpr std::uint32_t kAacFrameSamples = 1024;
// Windows の AAC エンコーダーの先頭の遅れ。出力の最初のフレームは、復号すると入力より前に
// 1 フレーム分の無音を含む。実機での確かめ方は docs/testing/beta6-video.md の B6-17（A/V 同期の
// 試験パターンで、音の時刻が映像に対してずれないこと）。
constexpr std::uint32_t kAacPrimingSamples = 1024;

std::vector<winrt::com_ptr<IMFActivate>> find_aac_encoders() {
    MFT_REGISTER_TYPE_INFO input{MFMediaType_Audio, MFAudioFormat_PCM};
    MFT_REGISTER_TYPE_INFO output{MFMediaType_Audio, MFAudioFormat_AAC};
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    std::vector<winrt::com_ptr<IMFActivate>> result;
    if (FAILED(::MFTEnumEx(
            MFT_CATEGORY_AUDIO_ENCODER,
            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, &input,
            &output, &activates, &count))) {
        return result;
    }
    for (UINT32 i = 0; i < count; ++i) {
        winrt::com_ptr<IMFActivate> activate;
        activate.attach(activates[i]);
        result.push_back(std::move(activate));
    }
    ::CoTaskMemFree(activates);
    return result;
}

// 48 kHz、ステレオの出力の形式のうち、ビットレートが bitrate を超えない最も高いものを選ぶ。
// Windows の AAC エンコーダーは 96、128、160、192 kbps だけを受け付けるので、任意の値を
// 設定せずに、エンコーダーが示す形式から選ぶ。
winrt::com_ptr<IMFMediaType> pick_output_type(IMFTransform& transform, std::uint32_t bitrate) {
    winrt::com_ptr<IMFMediaType> best;
    std::uint32_t best_bytes = 0;
    for (DWORD i = 0;; ++i) {
        winrt::com_ptr<IMFMediaType> type;
        if (FAILED(transform.GetOutputAvailableType(0, i, type.put()))) {
            break;
        }
        const auto rate = ::MFGetAttributeUINT32(type.get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
        const auto channels = ::MFGetAttributeUINT32(type.get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
        const auto bytes = ::MFGetAttributeUINT32(type.get(), MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 0);
        if (rate != kSampleRate || channels != kChannels || bytes == 0 ||
            static_cast<std::uint64_t>(bytes) * 8 > bitrate) {
            continue;
        }
        if (bytes > best_bytes) {
            best = type;
            best_bytes = bytes;
        }
    }
    if (best) {
        // ADTS のヘッダーを付けない（MP4 は AudioSpecificConfig を esds に持つ）。
        (void)best->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
    }
    return best;
}

winrt::com_ptr<IMFMediaType> make_pcm_type() {
    winrt::com_ptr<IMFMediaType> type;
    if (FAILED(::MFCreateMediaType(type.put()))) {
        return nullptr;
    }
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, kBitsPerSample);
    type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSampleRate);
    type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kChannels);
    type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kBytesPerFrame);
    type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSampleRate * kBytesPerFrame);
    return type;
}

std::int16_t to_pcm16(float sample) noexcept {
    // 範囲の外はクリップする（エンジンの出力はリミッターの後だが、念のため）。
    const float clamped = std::clamp(sample, -1.0F, 1.0F);
    return static_cast<std::int16_t>(std::lrint(clamped * 32767.0F));
}

}  // namespace

common::Result<std::unique_ptr<MfAacEncoder>, VideoIoError> MfAacEncoder::create(
    std::uint32_t bitrate) {
    auto runtime = std::make_unique<MfRuntime>();
    if (!runtime->is_ready()) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    const auto activates = find_aac_encoders();
    if (activates.empty()) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    for (const auto& activate : activates) {
        winrt::com_ptr<IMFTransform> transform;
        if (FAILED(
                activate->ActivateObject(winrt::guid_of<IMFTransform>(), transform.put_void()))) {
            continue;
        }
        // AAC のエンコーダーは出力の形式を先に決め、それに合う入力の形式を設定する決まり。
        const auto output = pick_output_type(*transform, bitrate);
        const auto input = make_pcm_type();
        if (!output || !input || FAILED(transform->SetOutputType(0, output.get(), 0)) ||
            FAILED(transform->SetInputType(0, input.get(), 0)) ||
            FAILED(start_mft_streaming(*transform))) {
            (void)activate->ShutdownObject();
            continue;
        }
        const auto chosen =
            ::MFGetAttributeUINT32(output.get(), MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 0) * 8;
        return std::make_unique<MfAacEncoder>(std::move(runtime), std::move(transform), chosen);
    }
    return common::make_unexpected(VideoIoError::kEncodeFailed);
}

MfAacEncoder::MfAacEncoder(std::unique_ptr<MfRuntime> runtime,
                           winrt::com_ptr<IMFTransform> transform, std::uint32_t bitrate)
    : runtime_(std::move(runtime)), transform_(std::move(transform)), bitrate_(bitrate) {}

MfAacEncoder::~MfAacEncoder() {
    end_mft_streaming(*transform_);
    // MFT を MfRuntime より先に解放する（MFShutdown の後に Media Foundation の
    // オブジェクトを残さない）。
    transform_ = nullptr;
}

std::uint32_t MfAacEncoder::priming_samples() const noexcept {
    return kAacPrimingSamples;
}

common::Result<std::vector<video::EncodedAudioFrame>, VideoIoError> MfAacEncoder::encode(
    std::span<const float> interleaved, std::int64_t sample_position) {
    std::vector<video::EncodedAudioFrame> out;
    if (interleaved.empty()) {
        return out;
    }
    if (!first_position_) {
        first_position_ = sample_position;
    }
    const auto frames = static_cast<std::uint32_t>(interleaved.size() / kChannels);
    pcm_.resize(interleaved.size());
    std::transform(interleaved.begin(), interleaved.end(), pcm_.begin(), to_pcm16);
    const std::uint32_t bytes = frames * kBytesPerFrame;
    auto input = make_mf_memory_sample(bytes);
    if (!input.sample) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    BYTE* data = nullptr;
    if (FAILED(input.buffer->Lock(&data, nullptr, nullptr))) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    std::memcpy(data, pcm_.data(), bytes);
    input.buffer->Unlock();
    input.buffer->SetCurrentLength(bytes);
    input.sample->SetSampleTime(samples_to_mf_time(sample_position));
    input.sample->SetSampleDuration(samples_to_mf_time(frames));
    HRESULT hr = transform_->ProcessInput(0, input.sample.get(), 0);
    if (hr == MF_E_NOTACCEPTING) {
        // 前の出力が残っている。取り出してから渡し直す。
        if (auto drained = drain(out); !drained) {
            return common::make_unexpected(drained.error());
        }
        hr = transform_->ProcessInput(0, input.sample.get(), 0);
    }
    if (FAILED(hr)) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    if (auto drained = drain(out); !drained) {
        return common::make_unexpected(drained.error());
    }
    return out;
}

common::Result<void, VideoIoError> MfAacEncoder::drain(std::vector<video::EncodedAudioFrame>& out) {
    while (true) {
        MfOutputSample sample;
        HRESULT error = S_OK;
        switch (pull_mft_output(*transform_, sample, error)) {
            case MfPullStatus::kOutput: {
                // AAC-LC の出力は 1 つが 1024 サンプルのフレーム 1 つ。位置は出したフレームの数から
                // 決める（MFT の時刻は入力の時刻をそのまま写したもので、先頭の遅れを含まない）。
                video::EncodedAudioFrame frame;
                frame.data = std::move(sample.data);
                frame.timestamp = *first_position_ - kAacPrimingSamples +
                                  frames_out_ * static_cast<std::int64_t>(kAacFrameSamples);
                frame.duration = kAacFrameSamples;
                if (!frame.data.empty()) {
                    ++frames_out_;
                    out.push_back(std::move(frame));
                }
                break;
            }
            case MfPullStatus::kNeedMoreInput:
                return {};
            case MfPullStatus::kStreamChanged:
            case MfPullStatus::kFailed:
                return common::make_unexpected(VideoIoError::kEncodeFailed);
        }
    }
}

}  // namespace vocroz::video_io
