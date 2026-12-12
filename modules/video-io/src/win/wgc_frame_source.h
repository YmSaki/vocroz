// SPDX-License-Identifier: AGPL-3.0-only
//
// video の FrameSource の Windows Graphics Capture による実装（ウィンドウと画面）
// （docs/adr/0046-video-architecture.md の「キャプチャ」）。
// フレームプールは CreateFreeThreaded（バッファ 2 枚）で作り、到着は OS のスレッドプールで受ける。
// 最新の 1 枚だけを持ち（メールボックス）、合成が遅れても古いフレームを溜めない。
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include <unknwn.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.System.Threading.h>

#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/ports/frame_source_listener.h"

#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {

/// ウィンドウか画面 1 つの取り込み。
/// スレッド安全性: 生成と破棄は pa-video のコントロールスレッドで行う。latest_frame() は合成
/// スレッドから、到着と喪失の処理は OS のスレッドプールから呼ばれる。
class WgcFrameSource final : public video::FrameSource {
public:
    /// 取り込みを始める。
    /// @param device         フレームを受け取るデバイス
    /// @param item           取り込む対象
    /// @param source_id      喪失を知らせるときのソースの ID
    /// @param capture_cursor マウスカーソルを含める
    /// @param target_exists  対象がまだあるかを返す。kTargetCheckInterval ごとにスレッドプールから
    ///                       呼ぶ。false を返したら喪失として知らせる
    /// @param listener       喪失を知らせる先。このオブジェクトより長く生存させる
    /// @throw winrt::hresult_error 取り込みを始められなかった
    WgcFrameSource(std::shared_ptr<GpuDevice> device,
                   winrt::Windows::Graphics::Capture::GraphicsCaptureItem item,
                   std::string source_id, bool capture_cursor, std::function<bool()> target_exists,
                   video::FrameSourceListener& listener);
    ~WgcFrameSource() override;

    WgcFrameSource(const WgcFrameSource&) = delete;
    WgcFrameSource& operator=(const WgcFrameSource&) = delete;

    [[nodiscard]] std::optional<video::FrameRef> latest_frame() override;

private:
    /// 到着と喪失のハンドラーが使う状態。ハンドラーはスレッドプールで動き、破棄の途中にも
    /// 呼ばれうるので、このオブジェクトとは別に共有して持たせる。
    struct Shared;

    std::shared_ptr<Shared> shared_;
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item_;
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
    winrt::event_token frame_arrived_token_{};
    winrt::event_token closed_token_{};
    winrt::Windows::System::Threading::ThreadPoolTimer check_timer_{nullptr};
};

}  // namespace vocroz::video_io
