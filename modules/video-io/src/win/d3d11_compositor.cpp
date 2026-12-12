// SPDX-License-Identifier: AGPL-3.0-only
//
// d3d11_compositor.h の実装。

#include "win/d3d11_compositor.h"

#include <array>
#include <utility>

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// 合成の下地（不透明の黒）。番組の映像に透明の部分を残さないため。
constexpr std::array<float, 4> kBlack{0.0F, 0.0F, 0.0F, 1.0F};

bool same_shape(const D3D11_TEXTURE2D_DESC& a, const D3D11_TEXTURE2D_DESC& b) noexcept {
    return a.Width == b.Width && a.Height == b.Height && a.Format == b.Format;
}

}  // namespace

common::Result<std::unique_ptr<D3d11Compositor>, VideoIoError> D3d11Compositor::create(
    std::shared_ptr<GpuDevice> device) {
    if (!device) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    auto renderer = D3d11QuadRenderer::create(device->device());
    if (!renderer) {
        return common::make_unexpected(renderer.error());
    }
    return std::make_unique<D3d11Compositor>(std::move(device), std::move(renderer).value());
}

D3d11Compositor::D3d11Compositor(std::shared_ptr<GpuDevice> device,
                                 std::unique_ptr<D3d11QuadRenderer> renderer)
    : device_(std::move(device)), renderer_(std::move(renderer)) {}

D3d11Compositor::Target* D3d11Compositor::acquire_target(video::Size size) {
    for (auto& target : targets_) {
        // 参照がここだけなら、エンコーダーもプレビューも使い終えている。参照を渡すのはこの
        // スレッドだけなので、1 と読めた後に増えることはない。
        if (target.size == size && target.handle.use_count() == 1) {
            return &target;
        }
    }
    // キャンバスの大きさを変えたら、前の大きさの空いた描画先は捨てる。
    std::erase_if(targets_, [size](const Target& target) {
        return target.size != size && target.handle.use_count() == 1;
    });
    if (targets_.size() >= kComposeTargetCount) {
        return nullptr;
    }
    auto texture = make_render_texture(device_->device(), size);
    if (!texture) {
        return nullptr;
    }
    winrt::com_ptr<ID3D11RenderTargetView> view;
    if (FAILED(device_->device().CreateRenderTargetView(texture.get(), nullptr, view.put()))) {
        return nullptr;
    }
    targets_.push_back(
        Target{std::make_shared<D3d11FrameHandle>(std::move(texture)), std::move(view), size});
    return &targets_.back();
}

winrt::com_ptr<ID3D11ShaderResourceView> D3d11Compositor::copy_for_sampling(
    ID3D11Texture2D& texture, std::size_t slot) {
    D3D11_TEXTURE2D_DESC desc{};
    texture.GetDesc(&desc);
    if (copies_.size() <= slot) {
        copies_.resize(slot + 1);
    }
    auto& copy = copies_[slot];
    if (copy) {
        D3D11_TEXTURE2D_DESC existing{};
        copy->GetDesc(&existing);
        if (!same_shape(existing, desc)) {
            copy = nullptr;
        }
    }
    if (!copy) {
        D3D11_TEXTURE2D_DESC copy_desc{};
        copy_desc.Width = desc.Width;
        copy_desc.Height = desc.Height;
        copy_desc.MipLevels = 1;
        copy_desc.ArraySize = 1;
        copy_desc.Format = desc.Format;
        copy_desc.SampleDesc.Count = 1;
        copy_desc.Usage = D3D11_USAGE_DEFAULT;
        copy_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->device().CreateTexture2D(&copy_desc, nullptr, copy.put()))) {
            return nullptr;
        }
    }
    device_->context().CopyResource(copy.get(), &texture);
    return make_shader_view(device_->device(), *copy);
}

common::Result<video::FrameRef, VideoIoError> D3d11Compositor::compose(
    const video::VideoCanvas& canvas, std::span<const video::ComposeItem> items) {
    ID3D11Device& device = device_->device();
    ID3D11DeviceContext& context = device_->context();
    if (is_device_lost(device.GetDeviceRemovedReason())) {
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    const video::Size size = video::canvas_size(canvas);
    const MultithreadLock lock(context);
    Target* target = acquire_target(size);
    if (target == nullptr) {
        return common::make_unexpected(is_device_lost(device.GetDeviceRemovedReason())
                                           ? VideoIoError::kDeviceLost
                                           : VideoIoError::kEncodeFailed);
    }
    context.ClearRenderTargetView(target->view.get(), kBlack.data());
    renderer_->begin(context, *target->view, size);
    std::size_t slot = 0;
    for (const auto& item : items) {
        const auto* frame = dynamic_cast<const D3d11FrameHandle*>(item.frame.handle.get());
        if (frame == nullptr) {
            continue;
        }
        auto view = make_shader_view(device, frame->texture());
        if (!view) {
            view = copy_for_sampling(frame->texture(), slot++);
        }
        if (!view) {
            continue;
        }
        renderer_->draw(context, *view, item.frame.size, item.source_rect, item.dest_rect,
                        item.opacity);
    }
    renderer_->end(context);
    if (is_device_lost(device.GetDeviceRemovedReason())) {
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    return video::FrameRef{target->handle, size, 0};
}

}  // namespace vocroz::video_io
