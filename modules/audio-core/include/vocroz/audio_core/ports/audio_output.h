// SPDX-License-Identifier: AGPL-3.0-only
//
// 物理デバイスへの音声出力のポート。device が WASAPI で実装し、テストでは FakeAudioOutput を使う。
#pragma once

#include <cstddef>
#include <cstdint>

#include "vocroz/audio_core/audio_device_error.h"
#include "vocroz/audio_core/ports/audio_device_listener.h"
#include "vocroz/audio_core/ports/audio_render_callback.h"
#include "vocroz/common/result.h"

namespace vocroz::audio_core {

/// 出力デバイス。1 つのインスタンスが 1 つのデバイスを表す。
/// 実装は内部フォーマット（kSampleRate、Float32）でコールバックを呼び、
/// デバイスのサンプルレートが違う場合は実装側で変換する。
class AudioOutput {
public:
    virtual ~AudioOutput() = default;

    /// 出力を開始し、以後デバイスの周期ごとにオーディオスレッドで callback.render() を呼ぶ。
    /// @param callback 出力するサンプルを生成するリスナー。stop() が戻るまで生存させる
    /// @param listener デバイスの抜去を受け取るリスナー。stop() が戻るまで生存させる
    /// @return 開始できたら成功。失敗の原因は AudioDeviceError
    /// エラー時の振る舞い: 失敗したら callback を呼ばない。別のデバイスへフォールバックしない。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    [[nodiscard]] virtual common::Result<void, AudioDeviceError> start(
        AudioRenderCallback& callback, AudioDeviceListener& listener) = 0;

    /// 出力を停止する。戻った時点で callback と listener はもう呼ばれない。開始前に呼んでもよい。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    virtual void stop() noexcept = 0;

    /// コールバックに渡すバッファの 1 フレームあたりのチャンネル数を返す。
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] virtual std::size_t channel_count() const noexcept = 0;

    /// デバイスのバッファが空になり、デバイスが無音で埋めたとみなした回数（XRUN）の累計を返す。
    /// 生成してからの累計で、stop() や次の start() で 0 に戻さない。
    /// 呼び出し側は前回の値との差で、増えたかどうかを判断する。
    /// @return XRUN の回数。数えられない実装は 0 を返し続ける
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] virtual std::uint64_t xrun_count() const noexcept = 0;
};

}  // namespace vocroz::audio_core
