// SPDX-License-Identifier: AGPL-3.0-only
//
// 出力のストリームで、デバイスのバッファの空きを AudioRenderCallback に書かせる。
// デバイスのイベントで起きたときにバッファが空になっていた回数を XRUN として数える。
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <audioclient.h>
#include <windows.h>
#include <wrl/client.h>

#include "vocroz/audio_core/ports/audio_render_callback.h"

#include "win/wasapi_stream_pump.h"

namespace vocroz::device::win {

/// 出力のバッファの受け渡し。
class WasapiRenderPump final : public WasapiStreamPump {
public:
    /// @param channels バッファのチャンネル数
    explicit WasapiRenderPump(std::size_t channels) noexcept : channels_(channels) {}

    /// サンプルを生成するコールバックを設定する。
    /// スレッド安全性: ストリームを開始する前に、コントロールスレッドから呼ぶ。
    void set_callback(audio_core::AudioRenderCallback& callback) noexcept {
        callback_ = &callback;
    }

    [[nodiscard]] HRESULT prepare(IAudioClient& client, UINT32 buffer_frames) override;
    [[nodiscard]] HRESULT pump(IAudioClient& client) noexcept VOCROZ_NONBLOCKING override;
    void release() noexcept override;

    /// デバイスのイベントで起きたとき、書いたサンプルをデバイスがすべて使い切っていた回数
    /// （XRUN）の累計。生成してからの累計で、ストリームを止めても 0 に戻さない。
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] std::uint64_t xrun_count() const noexcept {
        return xruns_.load(std::memory_order_relaxed);
    }

private:
    const std::size_t channels_;
    audio_core::AudioRenderCallback* callback_ = nullptr;
    Microsoft::WRL::ComPtr<IAudioRenderClient> render_client_;
    UINT32 buffer_frames_ = 0;
    // ストリームを始めてから 1 回でもバッファに書いたか。書く前の空のバッファは XRUN ではない。
    bool primed_ = false;
    std::atomic<std::uint64_t> xruns_{0};
};

}  // namespace vocroz::device::win
