// SPDX-License-Identifier: AGPL-3.0-only
//
// video の FrameHandle の D3D11 の実体。キャプチャのソースが作り、合成（V5）がテクスチャを読む。
// ドメインはこの型を知らず、FrameRef の大きさと時刻だけを見て受け渡す
// （docs/adr/0046-video-architecture.md）。
#pragma once

#include <utility>

#include <d3d11.h>
#include <winrt/Windows.Foundation.h>

#include "vocroz/video/frame_ref.h"

namespace vocroz::video_io {

/// D3D11 のテクスチャ 1 枚を持つフレーム。画素形式は DXGI_FORMAT_B8G8R8A8_UNORM。
/// Windows Graphics Capture のフレームなら、そのフレームも持ち、最後の参照が消えたときに閉じて
/// フレームプールのバッファを返す。
/// スレッド安全性: 作った後は変更しないので、どのスレッドから読んでもよい。
class D3d11FrameHandle final : public video::FrameHandle {
public:
    /// @param texture テクスチャ
    /// @param owner   テクスチャの持ち主（キャプチャのフレーム）。なければ nullptr
    explicit D3d11FrameHandle(winrt::com_ptr<ID3D11Texture2D> texture,
                              winrt::Windows::Foundation::IClosable owner = nullptr)
        : texture_(std::move(texture)), owner_(std::move(owner)) {}

    ~D3d11FrameHandle() override {
        if (owner_) {
            // Close は例外を出しうる（すでに閉じたなど）。破棄で例外を外に出さない。
            try {
                owner_.Close();
            } catch (...) {  // NOLINT(bugprone-empty-catch): 返せなくても次のフレームで取り戻す
            }
        }
    }

    D3d11FrameHandle(const D3d11FrameHandle&) = delete;
    D3d11FrameHandle& operator=(const D3d11FrameHandle&) = delete;

    /// テクスチャ。
    [[nodiscard]] ID3D11Texture2D& texture() const noexcept {
        return *texture_;
    }

private:
    winrt::com_ptr<ID3D11Texture2D> texture_;
    winrt::Windows::Foundation::IClosable owner_;
};

}  // namespace vocroz::video_io
