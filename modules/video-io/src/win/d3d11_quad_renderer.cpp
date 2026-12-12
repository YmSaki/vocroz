// SPDX-License-Identifier: AGPL-3.0-only
//
// d3d11_quad_renderer.h の実装。

#include "win/d3d11_quad_renderer.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include <d3dcompiler.h>

#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// 頂点は持たず、SV_VertexID から 4 隅を作る（三角形のストリップ）。頂点バッファと入力レイアウトを
// 要らなくし、矩形 1 つの描画を定数の更新と Draw(4) だけにする。
// 機能レベル 10_0（WARP と古い GPU）でも動くよう、シェーダーモデル 4.0 で書く。
constexpr std::string_view kShaderSource = R"(
cbuffer Quad : register(b0) {
    float4 dest;     // 描画先の左、上、右、下（正規化デバイス座標）
    float4 source;   // 読む範囲の左、上、右、下（テクスチャ座標）
    float4 opacity;  // x だけを使う
};
struct VsOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};
VsOut vs_main(uint id : SV_VertexID) {
    float2 corner = float2((float)(id & 1), (float)(id >> 1));
    VsOut o;
    o.position = float4(lerp(dest.x, dest.z, corner.x), lerp(dest.y, dest.w, corner.y), 0.0, 1.0);
    o.uv = float2(lerp(source.x, source.z, corner.x), lerp(source.y, source.w, corner.y));
    return o;
}
Texture2D frame_texture : register(t0);
SamplerState frame_sampler : register(s0);
float4 ps_main(VsOut i) : SV_Target {
    return frame_texture.Sample(frame_sampler, i.uv) * opacity.x;
}
)";

// 定数バッファの中身（16 バイトの倍数）。
struct QuadConstants {
    std::array<float, 4> dest;
    std::array<float, 4> source;
    std::array<float, 4> opacity;
};

VideoIoError error_of(ID3D11Device& device) noexcept {
    return is_device_lost(device.GetDeviceRemovedReason()) ? VideoIoError::kDeviceLost
                                                           : VideoIoError::kUnsupported;
}

winrt::com_ptr<ID3DBlob> compile(std::string_view entry, std::string_view target) {
    winrt::com_ptr<ID3DBlob> code;
    winrt::com_ptr<ID3DBlob> errors;
    const std::string entry_name{entry};
    const std::string target_name{target};
    if (FAILED(::D3DCompile(kShaderSource.data(), kShaderSource.size(), "vocroz_quad", nullptr,
                            nullptr, entry_name.c_str(), target_name.c_str(),
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), errors.put()))) {
        return nullptr;
    }
    return code;
}

float to_float(double value) noexcept {
    return static_cast<float>(value);
}

}  // namespace

common::Result<std::unique_ptr<D3d11QuadRenderer>, VideoIoError> D3d11QuadRenderer::create(
    ID3D11Device& device) {
    const auto vs_code = compile("vs_main", "vs_4_0");
    const auto ps_code = compile("ps_main", "ps_4_0");
    if (!vs_code || !ps_code) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    winrt::com_ptr<ID3D11VertexShader> vertex_shader;
    winrt::com_ptr<ID3D11PixelShader> pixel_shader;
    if (FAILED(device.CreateVertexShader(vs_code->GetBufferPointer(), vs_code->GetBufferSize(),
                                         nullptr, vertex_shader.put())) ||
        FAILED(device.CreatePixelShader(ps_code->GetBufferPointer(), ps_code->GetBufferSize(),
                                        nullptr, pixel_shader.put()))) {
        return common::make_unexpected(error_of(device));
    }

    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(QuadConstants);
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    winrt::com_ptr<ID3D11Buffer> constants;
    if (FAILED(device.CreateBuffer(&buffer, nullptr, constants.put()))) {
        return common::make_unexpected(error_of(device));
    }

    // 縮小と拡大は線形補間にする。範囲の外は端の画素を延ばし、隣のレイヤーの色を混ぜない。
    D3D11_SAMPLER_DESC sampler_desc{};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
    winrt::com_ptr<ID3D11SamplerState> sampler;
    if (FAILED(device.CreateSamplerState(&sampler_desc, sampler.put()))) {
        return common::make_unexpected(error_of(device));
    }

    // 乗算済みアルファの「上に重ねる」合成。
    D3D11_BLEND_DESC blend_desc{};
    auto& target = blend_desc.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_ONE;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    winrt::com_ptr<ID3D11BlendState> blend;
    if (FAILED(device.CreateBlendState(&blend_desc, blend.put()))) {
        return common::make_unexpected(error_of(device));
    }

    // 矩形は裏返らないが、頂点の巡回の向きに頼らないよう、裏面も描く。
    D3D11_RASTERIZER_DESC rasterizer_desc{};
    rasterizer_desc.FillMode = D3D11_FILL_SOLID;
    rasterizer_desc.CullMode = D3D11_CULL_NONE;
    rasterizer_desc.DepthClipEnable = TRUE;
    winrt::com_ptr<ID3D11RasterizerState> rasterizer;
    if (FAILED(device.CreateRasterizerState(&rasterizer_desc, rasterizer.put()))) {
        return common::make_unexpected(error_of(device));
    }

    return std::make_unique<D3d11QuadRenderer>(std::move(vertex_shader), std::move(pixel_shader),
                                               std::move(constants), std::move(sampler),
                                               std::move(blend), std::move(rasterizer));
}

D3d11QuadRenderer::D3d11QuadRenderer(winrt::com_ptr<ID3D11VertexShader> vertex_shader,
                                     winrt::com_ptr<ID3D11PixelShader> pixel_shader,
                                     winrt::com_ptr<ID3D11Buffer> constants,
                                     winrt::com_ptr<ID3D11SamplerState> sampler,
                                     winrt::com_ptr<ID3D11BlendState> blend,
                                     winrt::com_ptr<ID3D11RasterizerState> rasterizer)
    : vertex_shader_(std::move(vertex_shader)),
      pixel_shader_(std::move(pixel_shader)),
      constants_(std::move(constants)),
      sampler_(std::move(sampler)),
      blend_(std::move(blend)),
      rasterizer_(std::move(rasterizer)) {}

void D3d11QuadRenderer::begin(ID3D11DeviceContext& context, ID3D11RenderTargetView& target,
                              video::Size size) {
    target_size_ = size;
    ID3D11RenderTargetView* targets[] = {&target};
    context.OMSetRenderTargets(1, targets, nullptr);
    const std::array<float, 4> blend_factor{0.0F, 0.0F, 0.0F, 0.0F};
    context.OMSetBlendState(blend_.get(), blend_factor.data(), 0xFFFFFFFFU);
    context.OMSetDepthStencilState(nullptr, 0);
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(size.width);
    viewport.Height = static_cast<float>(size.height);
    viewport.MaxDepth = 1.0F;
    context.RSSetViewports(1, &viewport);
    context.RSSetState(rasterizer_.get());
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context.VSSetShader(vertex_shader_.get(), nullptr, 0);
    ID3D11Buffer* buffers[] = {constants_.get()};
    context.VSSetConstantBuffers(0, 1, buffers);
    context.PSSetShader(pixel_shader_.get(), nullptr, 0);
    context.PSSetConstantBuffers(0, 1, buffers);
    ID3D11SamplerState* samplers[] = {sampler_.get()};
    context.PSSetSamplers(0, 1, samplers);
    context.GSSetShader(nullptr, nullptr, 0);
}

void D3d11QuadRenderer::draw(ID3D11DeviceContext& context, ID3D11ShaderResourceView& source,
                             video::Size source_size, const video::Rect& source_rect,
                             const video::Rect& dest_rect, double opacity) {
    if (source_size.width == 0 || source_size.height == 0 || target_size_.width == 0 ||
        target_size_.height == 0) {
        return;
    }
    const double tw = target_size_.width;
    const double th = target_size_.height;
    const double sw = source_size.width;
    const double sh = source_size.height;
    // 画素の座標を、正規化デバイス座標（左下が -1、右上が 1）とテクスチャ座標（左上が 0）に直す。
    QuadConstants constants{};
    constants.dest = {to_float(dest_rect.x / tw * 2.0 - 1.0),
                      to_float(1.0 - dest_rect.y / th * 2.0),
                      to_float((dest_rect.x + dest_rect.width) / tw * 2.0 - 1.0),
                      to_float(1.0 - (dest_rect.y + dest_rect.height) / th * 2.0)};
    constants.source = {to_float(source_rect.x / sw), to_float(source_rect.y / sh),
                        to_float((source_rect.x + source_rect.width) / sw),
                        to_float((source_rect.y + source_rect.height) / sh)};
    constants.opacity = {to_float(opacity), 0.0F, 0.0F, 0.0F};
    context.UpdateSubresource(constants_.get(), 0, nullptr, &constants, 0, 0);
    ID3D11ShaderResourceView* views[] = {&source};
    context.PSSetShaderResources(0, 1, views);
    context.Draw(4, 0);
}

void D3d11QuadRenderer::end(ID3D11DeviceContext& context) {
    ID3D11ShaderResourceView* views[] = {nullptr};
    context.PSSetShaderResources(0, 1, views);
    context.OMSetRenderTargets(0, nullptr, nullptr);
}

winrt::com_ptr<ID3D11ShaderResourceView> make_shader_view(ID3D11Device& device,
                                                          ID3D11Texture2D& texture) {
    D3D11_TEXTURE2D_DESC desc{};
    texture.GetDesc(&desc);
    if ((desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) == 0) {
        return nullptr;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = desc.Format;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D.MostDetailedMip = 0;
    view.Texture2D.MipLevels = 1;
    winrt::com_ptr<ID3D11ShaderResourceView> result;
    if (FAILED(device.CreateShaderResourceView(&texture, &view, result.put()))) {
        return nullptr;
    }
    return result;
}

winrt::com_ptr<ID3D11Texture2D> make_render_texture(ID3D11Device& device, video::Size size) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    winrt::com_ptr<ID3D11Texture2D> texture;
    if (FAILED(device.CreateTexture2D(&desc, nullptr, texture.put()))) {
        return nullptr;
    }
    return texture;
}

MultithreadLock::MultithreadLock(ID3D11DeviceContext& context) {
    // 例外を出さないよう、capture() ではなく QueryInterface で取り出す。
    if (SUCCEEDED(
            context.QueryInterface(winrt::guid_of<ID3D11Multithread>(), multithread_.put_void()))) {
        multithread_->Enter();
    }
}

MultithreadLock::~MultithreadLock() {
    if (multithread_) {
        multithread_->Leave();
    }
}

}  // namespace vocroz::video_io
