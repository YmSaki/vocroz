// SPDX-License-Identifier: AGPL-3.0-only
//
// Media Foundation の H.264 エンコーダー（MFT）で、合成したフレームを H.264 にする
// （docs/adr/0046-video-architecture.md の「エンコーダー」）。
// - エンコーダーは、合成と同じ GPU のハードウェアエンコーダーを先に探し、なければ Windows に
//   付属するソフトウェアのエンコーダーを使う
// - 低遅延、B フレームなし、固定のビットレート。IDR は request_idr() で求めたフレームにする
//   （録画は 1 秒ごとに求める）
// - 合成した BGRA のフレームは GPU で NV12 にし（D3d11Nv12Converter）、GPU のテクスチャを
//   受け付けるエンコーダーにはそのまま、受け付けないエンコーダーには CPU のメモリに写して渡す
// - 非同期のエンコーダー（ハードウェアの MFT）は、イベントを待たずに覗き、入力を受け付けない
//   ときはそのフレームを捨てる。エンコードスレッドを待たせないため
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <d3d11.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <winrt/base.h>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/video_encoder.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_io_error.h"

#include "win/d3d11_gpu_device.h"
#include "win/d3d11_nv12_converter.h"
#include "win/mf_transform_utils.h"

namespace vocroz::video_io {

/// H.264 のエンコーダー。
/// スレッド安全性: 作ったスレッド（エンコードスレッド）からだけ使う。
class MfH264Encoder final : public video::VideoEncoder {
public:
    /// 作った部品。create() が組み立てて渡す。
    struct Parts {
        std::unique_ptr<MfRuntime> runtime;
        std::shared_ptr<GpuDevice> device;
        std::unique_ptr<D3d11Nv12Converter> converter;
        winrt::com_ptr<IMFActivate> activate;
        winrt::com_ptr<IMFTransform> transform;
        /// 非同期のエンコーダーのイベント。同期のエンコーダーなら nullptr。
        winrt::com_ptr<IMFMediaEventGenerator> events;
        /// GPU のテクスチャを渡す（DXGI のデバイスマネージャーを設定できた）。
        winrt::com_ptr<IMFDXGIDeviceManager> device_manager;
        bool hardware = false;
        video::VideoCanvas canvas;
    };

    /// エンコーダーを作る。
    /// @param device  合成と同じデバイス
    /// @param canvas  大きさとフレームレート
    /// @param bitrate ビットレート（bps）
    /// @return エンコーダー。Media Foundation か H.264 のエンコーダーか NV12 への変換がなければ
    ///         kUnsupported、デバイスが失われていれば kDeviceLost、どのエンコーダーも設定を
    ///         受け付けなければ kEncodeFailed
    /// スレッド安全性: COM を初期化したスレッドから呼ぶ。
    [[nodiscard]] static common::Result<std::unique_ptr<MfH264Encoder>, video::VideoIoError> create(
        std::shared_ptr<GpuDevice> device, const video::VideoCanvas& canvas, std::uint32_t bitrate);

    explicit MfH264Encoder(Parts parts);
    ~MfH264Encoder() override;
    MfH264Encoder(const MfH264Encoder&) = delete;
    MfH264Encoder& operator=(const MfH264Encoder&) = delete;

    [[nodiscard]] common::Result<std::vector<video::EncodedVideoFrame>, video::VideoIoError> encode(
        const video::FrameRef& frame, std::int64_t timestamp) override;

    void request_idr() override;

    /// ハードウェアのエンコーダーか。
    [[nodiscard]] bool hardware() const noexcept {
        return parts_.hardware;
    }

    /// GPU のテクスチャを直接渡しているか。
    [[nodiscard]] bool gpu_input() const noexcept {
        return static_cast<bool>(parts_.device_manager);
    }

private:
    [[nodiscard]] video::VideoIoError lost_or(video::VideoIoError otherwise) const noexcept;
    [[nodiscard]] ID3D11Texture2D* take_nv12_texture();
    [[nodiscard]] winrt::com_ptr<IMFSample> make_input_sample(ID3D11Texture2D& nv12);
    [[nodiscard]] common::Result<void, video::VideoIoError> submit(
        IMFSample& sample, std::vector<video::EncodedVideoFrame>& out);
    [[nodiscard]] common::Result<void, video::VideoIoError> drain(
        std::vector<video::EncodedVideoFrame>& out);
    [[nodiscard]] common::Result<void, video::VideoIoError> poll_events(
        std::vector<video::EncodedVideoFrame>& out);
    [[nodiscard]] common::Result<bool, video::VideoIoError> pull_one(
        std::vector<video::EncodedVideoFrame>& out);
    void refresh_sequence_header();

    Parts parts_;
    // NV12 のテクスチャ。GPU のテクスチャを渡すときは、エンコーダーが使い終えるまで次のフレームに
    // 使えないので数枚を使い回す。
    std::vector<winrt::com_ptr<ID3D11Texture2D>> nv12_textures_;
    // CPU のメモリに写すための読み出し用のテクスチャ。
    winrt::com_ptr<ID3D11Texture2D> staging_;
    // 出力の形式の SPS と PPS（Annex B）。IDR に SPS と PPS を付けないエンコーダーのために足す。
    std::vector<std::uint8_t> sequence_header_;
    // 非同期のエンコーダーが受け付けると知らせた入力の数。
    std::uint32_t need_input_ = 0;
    bool idr_requested_ = false;
};

}  // namespace vocroz::video_io
