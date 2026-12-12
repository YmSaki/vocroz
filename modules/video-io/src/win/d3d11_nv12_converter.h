// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成した BGRA8 のフレームを、H.264 のエンコーダーに渡す NV12（BT.709、リミテッドレンジ）に
// GPU で変換する部品（docs/adr/0046-video-architecture.md の「GPU 合成」）。
// 変換は ID3D11VideoProcessor に任せる。色の行列とレンジの変換をシェーダーで書かず、
// ドライバーの固定機能を使うので、GPU の負荷が小さく、色の扱いがプレーヤーと揃う。
// 録画（V7）と外部出力（V8）のエンコーダーがこの部品を使う。
#pragma once

#include <memory>

#include <d3d11_4.h>
#include <winrt/base.h>

#include "vocroz/common/result.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/video_io_error.h"

#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {

/// BGRA8 から NV12 への変換。大きさは作ったときに固定する（キャンバスの大きさを変えたら作り直す）。
/// スレッド安全性: 1 つのスレッド（エンコードスレッド）からだけ使う。
class D3d11Nv12Converter {
public:
    /// 変換の部品を作る。
    /// @param device デバイス
    /// @param size   入力と出力の大きさ（画素）。幅と高さは偶数（NV12 の色差は 2×2 画素に 1 つ）
    /// @return 部品。デバイスにビデオの機能がない、大きさが奇数、BGRA8 から NV12 への変換に
    ///         対応しなければ kUnsupported。デバイスが失われていれば kDeviceLost
    [[nodiscard]] static common::Result<std::unique_ptr<D3d11Nv12Converter>, video::VideoIoError>
    create(std::shared_ptr<GpuDevice> device, video::Size size);

    D3d11Nv12Converter(std::shared_ptr<GpuDevice> device, video::Size size,
                       winrt::com_ptr<ID3D11VideoDevice> video_device,
                       winrt::com_ptr<ID3D11VideoContext> video_context,
                       winrt::com_ptr<ID3D11VideoProcessorEnumerator> enumerator,
                       winrt::com_ptr<ID3D11VideoProcessor> processor);

    /// 変換の大きさ。
    [[nodiscard]] video::Size size() const noexcept {
        return size_;
    }

    /// source（BGRA8、size() の大きさ）を NV12 に変換して target に書く。
    /// @param source 入力。合成の描画先のテクスチャ
    /// @param target 出力。make_nv12_texture() で作った size() の大きさのテクスチャ
    /// @return 失敗したら kDeviceLost（デバイスが失われた）か kEncodeFailed
    [[nodiscard]] common::Result<void, video::VideoIoError> convert(ID3D11Texture2D& source,
                                                                    ID3D11Texture2D& target);

private:
    std::shared_ptr<GpuDevice> device_;
    video::Size size_;
    winrt::com_ptr<ID3D11VideoDevice> video_device_;
    winrt::com_ptr<ID3D11VideoContext> video_context_;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> enumerator_;
    winrt::com_ptr<ID3D11VideoProcessor> processor_;
};

/// ビデオプロセッサーの出力にできる NV12 のテクスチャを作る。
/// @return 作れなければ nullptr
[[nodiscard]] winrt::com_ptr<ID3D11Texture2D> make_nv12_texture(ID3D11Device& device,
                                                                video::Size size);

}  // namespace vocroz::video_io
