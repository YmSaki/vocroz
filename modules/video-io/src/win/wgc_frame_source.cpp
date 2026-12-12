// SPDX-License-Identifier: AGPL-3.0-only
//
// wgc_frame_source.h の実装。

#include "win/wgc_frame_source.h"

#include <algorithm>
#include <utility>

#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include "video_io_constants.h"
#include "win/d3d11_frame_handle.h"

namespace vocroz::video_io {
namespace {

namespace capture = winrt::Windows::Graphics::Capture;
using winrt::Windows::Foundation::Metadata::ApiInformation;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;

constexpr const wchar_t* kSessionClass = L"Windows.Graphics.Capture.GraphicsCaptureSession";

/// Windows Graphics Capture の時刻（QPC を 100 ns 単位に直したもの）を QPC の値に戻す。
/// 掛け算のあふれを避けるため、秒と端数に分けて換算する。
std::int64_t to_qpc(winrt::Windows::Foundation::TimeSpan time) {
    LARGE_INTEGER frequency{};
    ::QueryPerformanceFrequency(&frequency);
    const std::int64_t ticks = time.count();
    const std::int64_t seconds = ticks / kHundredNanosecondsPerSecond;
    const std::int64_t remainder = ticks % kHundredNanosecondsPerSecond;
    return seconds * frequency.QuadPart +
           remainder * frequency.QuadPart / kHundredNanosecondsPerSecond;
}

}  // namespace

struct WgcFrameSource::Shared {
    Shared(std::shared_ptr<GpuDevice> gpu, std::string id, video::FrameSourceListener& target)
        : device(std::move(gpu)), source_id(std::move(id)), listener(&target) {}

    std::shared_ptr<GpuDevice> device;
    const std::string source_id;

    /// 最新のフレーム。合成スレッドは読むだけで待たないよう、アトミックな shared_ptr で入れ替える。
    std::atomic<std::shared_ptr<const video::FrameRef>> latest;
    /// 対象を見失った。一度立てたら戻さない（別の対象へ暗黙に切り替えない）。
    std::atomic<bool> lost{false};

    /// フレームプールの今の大きさ。到着のハンドラーだけが読み書きする（到着は直列に呼ばれる）。
    winrt::Windows::Graphics::SizeInt32 pool_size{};

    /// 喪失の通知と破棄を直列にする。破棄の後に通知しないため。
    std::mutex listener_mutex;
    video::FrameSourceListener* listener;

    void on_frame_arrived(const capture::Direct3D11CaptureFramePool& pool);
    void on_lost();
};

void WgcFrameSource::Shared::on_frame_arrived(const capture::Direct3D11CaptureFramePool& pool) {
    if (lost.load()) {
        return;
    }
    const capture::Direct3D11CaptureFrame frame = pool.TryGetNextFrame();
    if (!frame) {
        return;
    }
    const auto content_size = frame.ContentSize();
    const auto access =
        frame.Surface()
            .as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(
        access->GetInterface(winrt::guid_of<ID3D11Texture2D>(), texture.put_void()));
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);

    // 対象の大きさが変わったら、プールを新しい大きさで作り直す。作り直すまでのフレームは、
    // テクスチャの中の内容の部分だけを使う。
    if (content_size.Width != pool_size.Width || content_size.Height != pool_size.Height) {
        pool_size = content_size;
        pool.Recreate(device->winrt_device(), DirectXPixelFormat::B8G8R8A8UIntNormalized,
                      kCaptureFramePoolBuffers, pool_size);
    }
    const video::Size size{
        std::min(static_cast<std::uint32_t>(std::max(content_size.Width, 0)), desc.Width),
        std::min(static_cast<std::uint32_t>(std::max(content_size.Height, 0)), desc.Height)};
    const std::int64_t captured_qpc = to_qpc(frame.SystemRelativeTime());
    auto handle = std::make_shared<const D3d11FrameHandle>(std::move(texture), frame);
    // 新しいフレームで古いフレームを捨てる（メールボックス）。古いフレームを合成が使っていれば、
    // 使い終わったときにプールへ返る。
    latest.store(std::make_shared<const video::FrameRef>(
        video::FrameRef{std::move(handle), size, captured_qpc}));
}

void WgcFrameSource::Shared::on_lost() {
    if (lost.exchange(true)) {
        return;
    }
    latest.store(nullptr);
    const std::scoped_lock lock(listener_mutex);
    if (listener != nullptr) {
        listener->on_source_lost(source_id);
    }
}

WgcFrameSource::WgcFrameSource(std::shared_ptr<GpuDevice> device, capture::GraphicsCaptureItem item,
                               std::string source_id, bool capture_cursor,
                               std::function<bool()> target_exists,
                               video::FrameSourceListener& listener)
    : shared_(std::make_shared<Shared>(std::move(device), std::move(source_id), listener)),
      item_(std::move(item)) {
    shared_->pool_size = item_.Size();
    // CreateFreeThreaded: 到着をスレッドプールで受ける。コントロールスレッドのメッセージループに
    // 頼らず、合成スレッドとも独立に最新のフレームを入れ替えられるようにするため。
    pool_ = capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
        shared_->device->winrt_device(), DirectXPixelFormat::B8G8R8A8UIntNormalized,
        kCaptureFramePoolBuffers, shared_->pool_size);
    // ハンドラーは弱い参照で状態を持つ。破棄の後に届いた到着は何もしない。
    const std::weak_ptr<Shared> weak = shared_;
    frame_arrived_token_ =
        pool_.FrameArrived([weak](const capture::Direct3D11CaptureFramePool& sender,
                                  const winrt::Windows::Foundation::IInspectable&) {
            const auto shared = weak.lock();
            if (!shared) {
                return;
            }
            try {
                shared->on_frame_arrived(sender);
            } catch (const winrt::hresult_error&) {
                // デバイスの喪失などで 1 枚を受け取れなくても、次の到着で取り直す。
                // 取り込みが続かなくなった場合の扱いは合成（デバイスの作り直し）が決める。
            }
        });
    closed_token_ = item_.Closed([weak](const capture::GraphicsCaptureItem&,
                                        const winrt::Windows::Foundation::IInspectable&) {
        if (const auto shared = weak.lock()) {
            shared->on_lost();
        }
    });

    session_ = pool_.CreateCaptureSession(item_);
    // カーソルの切り替えは Windows 10 2004 から。それより前の OS では常に含む。
    if (ApiInformation::IsPropertyPresent(kSessionClass, L"IsCursorCaptureEnabled")) {
        session_.IsCursorCaptureEnabled(capture_cursor);
    }
    // 黄色い枠は本番の画面の邪魔になる。消せるのは Windows 11 から。消せなくても取り込みは続ける。
    if (ApiInformation::IsPropertyPresent(kSessionClass, L"IsBorderRequired")) {
        try {
            session_.IsBorderRequired(false);
        } catch (const winrt::hresult_error&) {  // NOLINT(bugprone-empty-catch): 枠は見た目だけ
        }
    }
    session_.StartCapture();

    // Closed が届かない環境でも喪失を知らせるため、対象があるかを一定の間隔で確かめる。
    // 例外で生成をやめたときに止める人のいないタイマーを残さないよう、最後に作る。
    check_timer_ = winrt::Windows::System::Threading::ThreadPoolTimer::CreatePeriodicTimer(
        [weak, exists = std::move(target_exists)](
            const winrt::Windows::System::Threading::ThreadPoolTimer&) {
            const auto shared = weak.lock();
            if (shared && !shared->lost.load() && !exists()) {
                shared->on_lost();
            }
        },
        std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(kTargetCheckInterval));
}

WgcFrameSource::~WgcFrameSource() {
    // 喪失の通知の途中なら終わるまで待ち、以後は知らせない（リスナーはこの後に破棄されうる）。
    {
        const std::scoped_lock lock(shared_->listener_mutex);
        shared_->listener = nullptr;
    }
    shared_->lost.store(true);
    try {
        check_timer_.Cancel();
        pool_.FrameArrived(frame_arrived_token_);
        item_.Closed(closed_token_);
        session_.Close();
        pool_.Close();
    } catch (const winrt::hresult_error&) {  // NOLINT(bugprone-empty-catch): 破棄で例外を出さない
    }
    shared_->latest.store(nullptr);
}

std::optional<video::FrameRef> WgcFrameSource::latest_frame() {
    const auto latest = shared_->latest.load();
    if (!latest) {
        return std::nullopt;
    }
    return *latest;
}

}  // namespace vocroz::video_io
