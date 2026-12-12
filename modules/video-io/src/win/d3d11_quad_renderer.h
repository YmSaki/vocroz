// SPDX-License-Identifier: AGPL-3.0-only
//
// テクスチャの矩形を、描画先の矩形へ拡大縮小して描く Direct3D 11 の部品。合成（D3d11Compositor）と
// プレビューの縮小（WicPreviewEncoder）が使う（docs/adr/0046-video-architecture.md の「GPU
// 合成」）。 画素は乗算済みアルファの BGRA8 として扱い、不透明度を掛けて下に重ねる （出力 = 入力 ×
// 不透明度 + 下地 × (1 − 入力のアルファ × 不透明度)）。 シェーダーは起動時に D3DCompile
// でコンパイルする（Windows 10 に付属する d3dcompiler_47.dll）。
#pragma once

#include <memory>

#include <d3d11_4.h>
#include <winrt/base.h>

#include "vocroz/common/result.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video_io {

/// テクスチャの矩形を描く。
/// スレッド安全性: 1 つのスレッドからだけ使う。呼び出し側はデバイスのコンテキストの排他
/// （ID3D11Multithread::Enter）を持ったまま begin() から draw() までを呼ぶ。
class D3d11QuadRenderer {
public:
    /// シェーダーと描画の状態を作る。
    /// @return 作れなければ kDeviceLost（デバイスが失われた）か kUnsupported
    [[nodiscard]] static common::Result<std::unique_ptr<D3d11QuadRenderer>, video::VideoIoError>
    create(ID3D11Device& device);

    D3d11QuadRenderer(winrt::com_ptr<ID3D11VertexShader> vertex_shader,
                      winrt::com_ptr<ID3D11PixelShader> pixel_shader,
                      winrt::com_ptr<ID3D11Buffer> constants,
                      winrt::com_ptr<ID3D11SamplerState> sampler,
                      winrt::com_ptr<ID3D11BlendState> blend,
                      winrt::com_ptr<ID3D11RasterizerState> rasterizer);

    /// 描画先を決め、描画の状態をコンテキストに設定する。
    /// @param context 描画に使うコンテキスト
    /// @param target  描画先
    /// @param size    描画先の大きさ（画素）
    void begin(ID3D11DeviceContext& context, ID3D11RenderTargetView& target, video::Size size);

    /// source の source_rect（画素）を、描画先の dest_rect（画素）へ描く。begin() の後に呼ぶ。
    /// @param source      読むテクスチャのビュー
    /// @param source_size 読むテクスチャの大きさ（画素）
    void draw(ID3D11DeviceContext& context, ID3D11ShaderResourceView& source,
              video::Size source_size, const video::Rect& source_rect, const video::Rect& dest_rect,
              double opacity);

    /// 描画先とテクスチャの割り当てを外す（次に描画先を読むときの読み書きの重なりを避ける）。
    void end(ID3D11DeviceContext& context);

private:
    winrt::com_ptr<ID3D11VertexShader> vertex_shader_;
    winrt::com_ptr<ID3D11PixelShader> pixel_shader_;
    winrt::com_ptr<ID3D11Buffer> constants_;
    winrt::com_ptr<ID3D11SamplerState> sampler_;
    winrt::com_ptr<ID3D11BlendState> blend_;
    winrt::com_ptr<ID3D11RasterizerState> rasterizer_;
    video::Size target_size_;
};

/// テクスチャを読むビューを作る。シェーダーから読めないテクスチャ（Windows Graphics Capture の
/// フレームなど、作り手が決めた用途のもの）なら nullptr。
[[nodiscard]] winrt::com_ptr<ID3D11ShaderResourceView> make_shader_view(ID3D11Device& device,
                                                                        ID3D11Texture2D& texture);

/// 描画先にも読み元にもなる BGRA8 のテクスチャを作る。
/// @return 作れなければ nullptr
[[nodiscard]] winrt::com_ptr<ID3D11Texture2D> make_render_texture(ID3D11Device& device,
                                                                  video::Size size);

/// ID3D11Multithread の排他を、スコープの間だけ持つ。キャプチャの到着（スレッドプール）と
/// エンコードが同じデバイスのコンテキストを使うので、描画の状態の設定から描画までを、ほかの
/// スレッドの呼び出しと混ぜないため。
class MultithreadLock {
public:
    explicit MultithreadLock(ID3D11DeviceContext& context);
    ~MultithreadLock();
    MultithreadLock(const MultithreadLock&) = delete;
    MultithreadLock& operator=(const MultithreadLock&) = delete;

private:
    winrt::com_ptr<ID3D11Multithread> multithread_;
};

}  // namespace vocroz::video_io
