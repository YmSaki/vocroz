// SPDX-License-Identifier: AGPL-3.0-only
//
// Media Foundation
// の変換（MFT）のエンコーダーを動かす共通の手順（docs/adr/0046-video-architecture.md
// の「エンコーダー」）。H.264 と AAC のエンコーダーが同じ MFT
// の決まり（起動と終了、出力の取り出し、 出力のサンプルを自分で用意するかどうか）に従うので、ここに
// 1 つだけ置く。
#pragma once

#include <cstdint>
#include <vector>

#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <winrt/base.h>

namespace vocroz::video_io {

/// プロセスの中で Media Foundation を使えるようにし、破棄で後片付けする。MFStartup は参照の数を
/// 数えるので、エンコーダーごとに持ってよい。
/// スレッド安全性: COM を初期化したスレッドで作る。
class MfRuntime {
public:
    MfRuntime() noexcept;
    ~MfRuntime();
    MfRuntime(const MfRuntime&) = delete;
    MfRuntime& operator=(const MfRuntime&) = delete;

    /// Media Foundation を使えるなら true（Windows の N エディションや、メディアの機能のない
    /// Windows Server では false）。
    [[nodiscard]] bool is_ready() const noexcept {
        return ready_;
    }

private:
    bool ready_ = false;
};

/// MFT から取り出した出力のサンプル 1 つ。
struct MfOutputSample {
    std::vector<std::uint8_t> data;
    /// 時刻と長さ（100 ns の刻み）。
    std::int64_t time = 0;
    std::int64_t duration = 0;
    /// ほかのサンプルなしで復号できる（H.264 では IDR）。
    bool clean_point = false;
};

/// pull_mft_output() の結果。
enum class MfPullStatus {
    /// 1 つ取り出した。
    kOutput,
    /// もう出力がない（次の入力が要る）。
    kNeedMoreInput,
    /// 出力の形式が変わった。呼び出し側が形式を設定し直してから、また取り出す。
    kStreamChanged,
    /// 失敗した。
    kFailed,
};

/// MFT から出力を 1 つ取り出す。MFT がサンプルを用意しないなら、ここで用意する。
/// @param transform MFT
/// @param out       取り出したサンプル（kOutput のときだけ書く）
/// @param error     kFailed のときの HRESULT
/// スレッド安全性: MFT を使うスレッド（エンコードスレッド）から呼ぶ。
[[nodiscard]] MfPullStatus pull_mft_output(IMFTransform& transform, MfOutputSample& out,
                                           HRESULT& error);

/// メモリのバッファを 1 つ持つサンプル。
struct MfMemorySample {
    winrt::com_ptr<IMFSample> sample;
    winrt::com_ptr<IMFMediaBuffer> buffer;
};

/// メモリのバッファを 1 つ持つサンプルを作る。
/// @param bytes バッファの大きさ
/// @return サンプルとバッファ。作れなければどちらも nullptr
[[nodiscard]] MfMemorySample make_mf_memory_sample(std::uint32_t bytes);

/// エンコーダーの開始の知らせ（ストリーミングの開始とストリームの開始）を送る。
/// @return 送れなければ失敗の HRESULT
[[nodiscard]] HRESULT start_mft_streaming(IMFTransform& transform) noexcept;

/// エンコーダーの終了の知らせを送る。失敗しても何もしない（破棄の途中で呼ぶため）。
void end_mft_streaming(IMFTransform& transform) noexcept;

/// 100 ns の刻みと、kVideoTimescale（48 kHz のサンプル）の刻みの変換。どちらも丸めるので、
/// サンプルの位置を 100 ns にして戻すと元の値になる（100 ns の刻みの方が細かいため）。
[[nodiscard]] std::int64_t samples_to_mf_time(std::int64_t samples) noexcept;
[[nodiscard]] std::int64_t mf_time_to_samples(std::int64_t time) noexcept;

}  // namespace vocroz::video_io
