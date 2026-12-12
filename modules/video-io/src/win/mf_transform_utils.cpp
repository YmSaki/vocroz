// SPDX-License-Identifier: AGPL-3.0-only
//
// mf_transform_utils.h の実装。

#include "win/mf_transform_utils.h"

#include <cstring>

#include <mferror.h>

#include "vocroz/video/constants.h"

namespace vocroz::video_io {
namespace {

// Media Foundation の時刻の 1 秒の刻み数（100 ns）。
constexpr std::int64_t kMfTimePerSecond = 10'000'000;

// 正の値でも負の値でも、最も近い整数に丸めて割る。
std::int64_t divide_rounded(std::int64_t numerator, std::int64_t denominator) noexcept {
    const std::int64_t half = denominator / 2;
    return numerator >= 0 ? (numerator + half) / denominator : (numerator - half) / denominator;
}

}  // namespace

MfRuntime::MfRuntime() noexcept {
    // LITE: ソケットの機能（ネットワークのソース）を使わない。
    ready_ = SUCCEEDED(::MFStartup(MF_VERSION, MFSTARTUP_LITE));
}

MfRuntime::~MfRuntime() {
    if (ready_) {
        ::MFShutdown();
    }
}

MfMemorySample make_mf_memory_sample(std::uint32_t bytes) {
    MfMemorySample result;
    if (FAILED(::MFCreateSample(result.sample.put())) ||
        FAILED(::MFCreateMemoryBuffer(bytes, result.buffer.put())) ||
        FAILED(result.sample->AddBuffer(result.buffer.get()))) {
        return {};
    }
    return result;
}

MfPullStatus pull_mft_output(IMFTransform& transform, MfOutputSample& out, HRESULT& error) {
    MFT_OUTPUT_STREAM_INFO info{};
    if (const HRESULT hr = transform.GetOutputStreamInfo(0, &info); FAILED(hr)) {
        error = hr;
        return MfPullStatus::kFailed;
    }
    MFT_OUTPUT_DATA_BUFFER output{};
    MfMemorySample own;
    const bool provides = (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                           MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    if (!provides) {
        own = make_mf_memory_sample(info.cbSize);
        if (!own.sample) {
            error = E_OUTOFMEMORY;
            return MfPullStatus::kFailed;
        }
        output.pSample = own.sample.get();
    }
    DWORD status = 0;
    const HRESULT hr = transform.ProcessOutput(0, 1, &output, &status);
    // MFT が用意したサンプルとイベントは、こちらが解放する決まり。
    winrt::com_ptr<IMFSample> sample;
    if (provides && output.pSample != nullptr) {
        sample.attach(output.pSample);
    } else {
        sample = own.sample;
    }
    if (output.pEvents != nullptr) {
        output.pEvents->Release();
    }
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
        return MfPullStatus::kNeedMoreInput;
    }
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        return MfPullStatus::kStreamChanged;
    }
    if (FAILED(hr) || !sample) {
        error = FAILED(hr) ? hr : E_UNEXPECTED;
        return MfPullStatus::kFailed;
    }
    winrt::com_ptr<IMFMediaBuffer> buffer;
    if (const HRESULT convert = sample->ConvertToContiguousBuffer(buffer.put()); FAILED(convert)) {
        error = convert;
        return MfPullStatus::kFailed;
    }
    BYTE* data = nullptr;
    DWORD length = 0;
    if (const HRESULT lock = buffer->Lock(&data, nullptr, &length); FAILED(lock)) {
        error = lock;
        return MfPullStatus::kFailed;
    }
    out.data.assign(data, data + length);
    buffer->Unlock();
    LONGLONG time = 0;
    LONGLONG duration = 0;
    out.time = SUCCEEDED(sample->GetSampleTime(&time)) ? time : 0;
    out.duration = SUCCEEDED(sample->GetSampleDuration(&duration)) ? duration : 0;
    out.clean_point = ::MFGetAttributeUINT32(sample.get(), MFSampleExtension_CleanPoint, 0) != 0;
    return MfPullStatus::kOutput;
}

HRESULT start_mft_streaming(IMFTransform& transform) noexcept {
    if (const HRESULT hr = transform.ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        FAILED(hr)) {
        return hr;
    }
    return transform.ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
}

void end_mft_streaming(IMFTransform& transform) noexcept {
    (void)transform.ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    (void)transform.ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
}

std::int64_t samples_to_mf_time(std::int64_t samples) noexcept {
    return divide_rounded(samples * kMfTimePerSecond, video::kVideoTimescale);
}

std::int64_t mf_time_to_samples(std::int64_t time) noexcept {
    return divide_rounded(time * video::kVideoTimescale, kMfTimePerSecond);
}

}  // namespace vocroz::video_io
