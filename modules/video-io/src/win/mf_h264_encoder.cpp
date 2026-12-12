// SPDX-License-Identifier: AGPL-3.0-only
//
// mf_h264_encoder.h の実装。

#include "win/mf_h264_encoder.h"

#include <cstring>
#include <optional>
#include <utility>

#include <codecapi.h>
#include <dxgi.h>
#include <mfapi.h>
#include <mferror.h>
#include <oleauto.h>
#include <strmif.h>

#include "vocroz/video/constants.h"
#include "vocroz/video/geometry.h"

#include "win/d3d11_frame_handle.h"
#include "win/d3d11_quad_renderer.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// GPU のテクスチャを渡すときに使い回す NV12 のテクスチャの上限。ハードウェアのエンコーダーが
// 中に持つ入力の数（数枚）より多く、足りなければそのフレームを捨てる。
constexpr std::size_t kMaxNv12Textures = 8;

// H.264 の NAL の種類（SPS）。
constexpr std::uint8_t kNalTypeSps = 7;

using Activates = std::vector<winrt::com_ptr<IMFActivate>>;

Activates take_activates(IMFActivate** activates, UINT32 count) {
    Activates result;
    for (UINT32 i = 0; i < count; ++i) {
        winrt::com_ptr<IMFActivate> activate;
        activate.attach(activates[i]);
        result.push_back(std::move(activate));
    }
    ::CoTaskMemFree(activates);
    return result;
}

std::optional<LUID> adapter_luid(ID3D11Device& device) {
    winrt::com_ptr<IDXGIDevice> dxgi;
    winrt::com_ptr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(device.QueryInterface(winrt::guid_of<IDXGIDevice>(), dxgi.put_void())) ||
        FAILED(dxgi->GetAdapter(adapter.put())) || FAILED(adapter->GetDesc(&desc))) {
        return std::nullopt;
    }
    return desc.AdapterLuid;
}

// 合成と同じアダプターのハードウェアのエンコーダー。別のアダプターのエンコーダーにはテクスチャを
// 渡せないので、アダプターで絞る。
Activates find_hardware_encoders(ID3D11Device& device) {
    MFT_REGISTER_TYPE_INFO input{MFMediaType_Video, MFVideoFormat_NV12};
    MFT_REGISTER_TYPE_INFO output{MFMediaType_Video, MFVideoFormat_H264};
    const auto luid = adapter_luid(device);
    if (!luid) {
        return {};
    }
    winrt::com_ptr<IMFAttributes> attributes;
    if (FAILED(::MFCreateAttributes(attributes.put(), 1)) ||
        FAILED(attributes->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8*>(&*luid),
                                   sizeof(LUID)))) {
        return {};
    }
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    if (FAILED(::MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER,
                          MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &input, &output,
                          attributes.get(), &activates, &count))) {
        return {};
    }
    return take_activates(activates, count);
}

// Windows に付属するソフトウェアのエンコーダー（同期の MFT）。
Activates find_software_encoders() {
    MFT_REGISTER_TYPE_INFO input{MFMediaType_Video, MFVideoFormat_NV12};
    MFT_REGISTER_TYPE_INFO output{MFMediaType_Video, MFVideoFormat_H264};
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    if (FAILED(::MFTEnumEx(
            MFT_CATEGORY_VIDEO_ENCODER,
            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, &input,
            &output, &activates, &count))) {
        return {};
    }
    return take_activates(activates, count);
}

void set_codec_value(ICodecAPI& codec, const GUID& key, ULONG value) {
    VARIANT variant;
    ::VariantInit(&variant);
    variant.vt = VT_UI4;
    variant.ulVal = value;
    // 対応しない設定は無視する（エンコーダーの既定で動く）。
    (void)codec.SetValue(&key, &variant);
}

void set_codec_flag(ICodecAPI& codec, const GUID& key) {
    VARIANT variant;
    ::VariantInit(&variant);
    variant.vt = VT_BOOL;
    variant.boolVal = VARIANT_TRUE;
    (void)codec.SetValue(&key, &variant);
}

// 低遅延、B フレームなし、固定のビットレート、GOP は 1 秒。形式を設定する前に設定する（設定の後
// ではレート制御を変えられないエンコーダーがあるため）。
void configure_codec(IMFTransform& transform, const video::VideoCanvas& canvas,
                     std::uint32_t bitrate) {
    winrt::com_ptr<ICodecAPI> codec;
    if (FAILED(transform.QueryInterface(winrt::guid_of<ICodecAPI>(), codec.put_void()))) {
        return;
    }
    set_codec_value(*codec, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    set_codec_value(*codec, CODECAPI_AVEncCommonMeanBitRate, bitrate);
    set_codec_value(*codec, CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    set_codec_value(*codec, CODECAPI_AVEncMPVGOPSize, canvas.fps);
    set_codec_flag(*codec, CODECAPI_AVLowLatencyMode);
}

void set_video_attributes(IMFMediaType& type, const video::VideoCanvas& canvas) {
    ::MFSetAttributeSize(&type, MF_MT_FRAME_SIZE, canvas.width, canvas.height);
    ::MFSetAttributeRatio(&type, MF_MT_FRAME_RATE, canvas.fps, 1);
    ::MFSetAttributeRatio(&type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type.SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
}

winrt::com_ptr<IMFMediaType> make_output_type(const video::VideoCanvas& canvas,
                                              std::uint32_t bitrate, UINT32 profile) {
    winrt::com_ptr<IMFMediaType> type;
    if (FAILED(::MFCreateMediaType(type.put()))) {
        return nullptr;
    }
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    type->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
    type->SetUINT32(MF_MT_MPEG2_PROFILE, profile);
    // NV12 への変換（BT.709、リミテッドレンジ）と同じ色の情報を SPS に書かせ、プレーヤーの
    // 色の解釈を合わせる。
    type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    set_video_attributes(*type, canvas);
    return type;
}

bool set_output_type(IMFTransform& transform, const video::VideoCanvas& canvas,
                     std::uint32_t bitrate) {
    // High を先に試す（同じビットレートで画質がよい）。受け付けなければ Main にする。
    for (const UINT32 profile : {static_cast<UINT32>(eAVEncH264VProfile_High),
                                 static_cast<UINT32>(eAVEncH264VProfile_Main)}) {
        const auto type = make_output_type(canvas, bitrate, profile);
        if (type && SUCCEEDED(transform.SetOutputType(0, type.get(), 0))) {
            return true;
        }
    }
    return false;
}

bool set_input_type(IMFTransform& transform, const video::VideoCanvas& canvas) {
    winrt::com_ptr<IMFMediaType> type;
    if (SUCCEEDED(::MFCreateMediaType(type.put()))) {
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        type->SetUINT32(MF_MT_DEFAULT_STRIDE, canvas.width);
        set_video_attributes(*type, canvas);
        if (SUCCEEDED(transform.SetInputType(0, type.get(), 0))) {
            return true;
        }
    }
    // 自分で作った形式を受け付けないエンコーダーには、エンコーダーが示す NV12 の形式に大きさと
    // フレームレートを足して設定する。
    for (DWORD i = 0;; ++i) {
        winrt::com_ptr<IMFMediaType> available;
        if (FAILED(transform.GetInputAvailableType(0, i, available.put()))) {
            return false;
        }
        GUID subtype{};
        if (FAILED(available->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_NV12) {
            continue;
        }
        set_video_attributes(*available, canvas);
        if (SUCCEEDED(transform.SetInputType(0, available.get(), 0))) {
            return true;
        }
    }
}

// GPU のテクスチャを渡せるエンコーダーなら、DXGI のデバイスマネージャーを渡す。渡せなければ
// nullptr（CPU のメモリで渡す）。
winrt::com_ptr<IMFDXGIDeviceManager> attach_device_manager(IMFTransform& transform,
                                                           IMFAttributes& attributes,
                                                           ID3D11Device& device) {
    if (::MFGetAttributeUINT32(&attributes, MF_SA_D3D11_AWARE, FALSE) == FALSE) {
        return nullptr;
    }
    UINT token = 0;
    winrt::com_ptr<IMFDXGIDeviceManager> manager;
    if (FAILED(::MFCreateDXGIDeviceManager(&token, manager.put())) ||
        FAILED(manager->ResetDevice(&device, token)) ||
        FAILED(transform.ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                        reinterpret_cast<ULONG_PTR>(manager.get())))) {
        return nullptr;
    }
    return manager;
}

// エンコーダー 1 つを設定する。設定できなければ std::nullopt。
std::optional<MfH264Encoder::Parts> configure(const winrt::com_ptr<IMFActivate>& activate,
                                              GpuDevice& device, const video::VideoCanvas& canvas,
                                              std::uint32_t bitrate, bool hardware) {
    MfH264Encoder::Parts parts;
    if (FAILED(
            activate->ActivateObject(winrt::guid_of<IMFTransform>(), parts.transform.put_void()))) {
        return std::nullopt;
    }
    IMFTransform& transform = *parts.transform;
    winrt::com_ptr<IMFAttributes> attributes;
    if (SUCCEEDED(transform.GetAttributes(attributes.put())) && attributes) {
        if (::MFGetAttributeUINT32(attributes.get(), MF_TRANSFORM_ASYNC, FALSE) != FALSE) {
            // 非同期の MFT は、使う側が非同期の決まりを知っていると知らせるまで使えない。
            if (FAILED(attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE))) {
                return std::nullopt;
            }
            parts.events = parts.transform.try_as<IMFMediaEventGenerator>();
            if (!parts.events) {
                return std::nullopt;
            }
        }
        (void)attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
        parts.device_manager = attach_device_manager(transform, *attributes, device.device());
    }
    configure_codec(transform, canvas, bitrate);
    if (!set_output_type(transform, canvas, bitrate) || !set_input_type(transform, canvas) ||
        FAILED(start_mft_streaming(transform))) {
        return std::nullopt;
    }
    parts.activate = activate;
    parts.hardware = hardware;
    parts.canvas = canvas;
    return parts;
}

bool contains_sps(const std::vector<std::uint8_t>& annexb) {
    for (std::size_t i = 0; i + 3 < annexb.size(); ++i) {
        if (annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 1 &&
            (annexb[i + 3] & 0x1F) == kNalTypeSps) {
            return true;
        }
    }
    return false;
}

winrt::com_ptr<ID3D11Texture2D> make_encoder_input_texture(ID3D11Device& device, video::Size size) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    // ビデオプロセッサーの出力（描画先）と、エンコーダーの入力の両方に使う。エンコーダーの入力の
    // 指定を受け付けないドライバーでは、描画先だけで作る（make_nv12_texture() と同じ）。
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_VIDEO_ENCODER;
    winrt::com_ptr<ID3D11Texture2D> texture;
    if (SUCCEEDED(device.CreateTexture2D(&desc, nullptr, texture.put()))) {
        return texture;
    }
    return make_nv12_texture(device, size);
}

}  // namespace

common::Result<std::unique_ptr<MfH264Encoder>, VideoIoError> MfH264Encoder::create(
    std::shared_ptr<GpuDevice> device, const video::VideoCanvas& canvas, std::uint32_t bitrate) {
    if (!device) {
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    auto runtime = std::make_unique<MfRuntime>();
    if (!runtime->is_ready()) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    auto converter = D3d11Nv12Converter::create(device, video::Size{canvas.width, canvas.height});
    if (!converter) {
        return common::make_unexpected(converter.error());
    }
    bool found = false;
    for (const bool hardware : {true, false}) {
        const auto activates =
            hardware ? find_hardware_encoders(device->device()) : find_software_encoders();
        for (const auto& activate : activates) {
            found = true;
            auto parts = configure(activate, *device, canvas, bitrate, hardware);
            if (!parts) {
                (void)activate->ShutdownObject();
                continue;
            }
            parts->runtime = std::move(runtime);
            parts->device = std::move(device);
            parts->converter = std::move(converter).value();
            return std::make_unique<MfH264Encoder>(std::move(*parts));
        }
    }
    if (is_device_lost(device->device().GetDeviceRemovedReason())) {
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    return common::make_unexpected(found ? VideoIoError::kEncodeFailed
                                         : VideoIoError::kUnsupported);
}

MfH264Encoder::MfH264Encoder(Parts parts) : parts_(std::move(parts)) {
    refresh_sequence_header();
}

MfH264Encoder::~MfH264Encoder() {
    end_mft_streaming(*parts_.transform);
    if (parts_.device_manager) {
        (void)parts_.transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
    }
    parts_.events = nullptr;
    parts_.transform = nullptr;
    // ハードウェアの MFT は ShutdownObject で中のスレッドと資源を手放す。MfRuntime（MFShutdown）
    // より先に行う。
    (void)parts_.activate->ShutdownObject();
    parts_.activate = nullptr;
}

void MfH264Encoder::request_idr() {
    idr_requested_ = true;
}

VideoIoError MfH264Encoder::lost_or(VideoIoError otherwise) const noexcept {
    return is_device_lost(parts_.device->device().GetDeviceRemovedReason())
               ? VideoIoError::kDeviceLost
               : otherwise;
}

common::Result<std::vector<video::EncodedVideoFrame>, VideoIoError> MfH264Encoder::encode(
    const video::FrameRef& frame, std::int64_t timestamp) {
    std::vector<video::EncodedVideoFrame> out;
    const auto* handle = dynamic_cast<const D3d11FrameHandle*>(frame.handle.get());
    if (handle == nullptr) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    if (parts_.events) {
        if (auto polled = poll_events(out); !polled) {
            return common::make_unexpected(polled.error());
        }
        if (need_input_ == 0) {
            // エンコーダーが追いついていない。待たずにこのフレームを捨てる。
            return out;
        }
    }
    ID3D11Texture2D* nv12 = take_nv12_texture();
    if (nv12 == nullptr) {
        // 使い回すテクスチャがすべてエンコーダーの中にある。同じく捨てる。
        return out;
    }
    if (auto converted = parts_.converter->convert(handle->texture(), *nv12); !converted) {
        return common::make_unexpected(converted.error());
    }
    const auto sample = make_input_sample(*nv12);
    if (!sample) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    sample->SetSampleTime(samples_to_mf_time(timestamp));
    sample->SetSampleDuration(samples_to_mf_time(video::kVideoTimescale / parts_.canvas.fps));
    if (idr_requested_) {
        if (const auto codec = parts_.transform.try_as<ICodecAPI>()) {
            VARIANT variant;
            ::VariantInit(&variant);
            variant.vt = VT_UI4;
            variant.ulVal = 1;
            (void)codec->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &variant);
        }
        idr_requested_ = false;
    }
    if (auto submitted = submit(*sample, out); !submitted) {
        return common::make_unexpected(submitted.error());
    }
    return out;
}

ID3D11Texture2D* MfH264Encoder::take_nv12_texture() {
    for (auto& texture : nv12_textures_) {
        // 参照がこちらの 1 つだけなら、エンコーダーは使い終えている。
        texture->AddRef();
        if (texture->Release() == 1) {
            return texture.get();
        }
    }
    if (nv12_textures_.size() >= kMaxNv12Textures) {
        return nullptr;
    }
    auto texture = make_encoder_input_texture(
        parts_.device->device(), video::Size{parts_.canvas.width, parts_.canvas.height});
    if (!texture) {
        return nullptr;
    }
    nv12_textures_.push_back(std::move(texture));
    return nv12_textures_.back().get();
}

winrt::com_ptr<IMFSample> MfH264Encoder::make_input_sample(ID3D11Texture2D& nv12) {
    if (parts_.device_manager) {
        winrt::com_ptr<IMFMediaBuffer> buffer;
        winrt::com_ptr<IMFSample> sample;
        if (FAILED(::MFCreateDXGISurfaceBuffer(winrt::guid_of<ID3D11Texture2D>(), &nv12, 0, FALSE,
                                               buffer.put())) ||
            FAILED(::MFCreateSample(sample.put())) || FAILED(sample->AddBuffer(buffer.get()))) {
            return nullptr;
        }
        DWORD length = 0;
        if (const auto buffer2d = buffer.try_as<IMF2DBuffer>();
            buffer2d && SUCCEEDED(buffer2d->GetContiguousLength(&length))) {
            buffer->SetCurrentLength(length);
        }
        return sample;
    }
    // CPU のメモリに写す。ソフトウェアのエンコーダーは GPU のテクスチャを読めないため。
    const std::uint32_t width = parts_.canvas.width;
    const std::uint32_t height = parts_.canvas.height;
    ID3D11Device& device = parts_.device->device();
    ID3D11DeviceContext& context = parts_.device->context();
    if (!staging_) {
        D3D11_TEXTURE2D_DESC desc{};
        nv12.GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device.CreateTexture2D(&desc, nullptr, staging_.put()))) {
            return nullptr;
        }
    }
    const std::uint32_t bytes = width * height * 3 / 2;
    auto sample = make_mf_memory_sample(bytes);
    if (!sample.sample) {
        return nullptr;
    }
    BYTE* target = nullptr;
    if (FAILED(sample.buffer->Lock(&target, nullptr, nullptr))) {
        return nullptr;
    }
    bool copied = false;
    {
        const MultithreadLock lock(context);
        context.CopyResource(staging_.get(), &nv12);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context.Map(staging_.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            const auto* source = static_cast<const std::uint8_t*>(mapped.pData);
            // NV12 は Y の面（height 行）の後ろに、Cb と Cr を交互に並べた面（height / 2
            // 行）が続く。
            for (std::uint32_t row = 0; row < height + height / 2; ++row) {
                std::memcpy(target + static_cast<std::size_t>(row) * width,
                            source + static_cast<std::size_t>(row) * mapped.RowPitch, width);
            }
            context.Unmap(staging_.get(), 0);
            copied = true;
        }
    }
    sample.buffer->Unlock();
    if (!copied) {
        return nullptr;
    }
    sample.buffer->SetCurrentLength(bytes);
    return sample.sample;
}

common::Result<void, VideoIoError> MfH264Encoder::submit(
    IMFSample& sample, std::vector<video::EncodedVideoFrame>& out) {
    HRESULT hr = parts_.transform->ProcessInput(0, &sample, 0);
    if (!parts_.events && hr == MF_E_NOTACCEPTING) {
        // 同期のエンコーダーに前の出力が残っている。取り出してから渡し直す。
        if (auto drained = drain(out); !drained) {
            return drained;
        }
        hr = parts_.transform->ProcessInput(0, &sample, 0);
    }
    if (FAILED(hr)) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    if (parts_.events) {
        --need_input_;
        return poll_events(out);
    }
    return drain(out);
}

common::Result<void, VideoIoError> MfH264Encoder::drain(
    std::vector<video::EncodedVideoFrame>& out) {
    while (true) {
        auto pulled = pull_one(out);
        if (!pulled) {
            return common::make_unexpected(pulled.error());
        }
        if (!pulled.value()) {
            return {};
        }
    }
}

common::Result<void, VideoIoError> MfH264Encoder::poll_events(
    std::vector<video::EncodedVideoFrame>& out) {
    while (true) {
        winrt::com_ptr<IMFMediaEvent> event;
        const HRESULT hr = parts_.events->GetEvent(MF_EVENT_FLAG_NO_WAIT, event.put());
        if (hr == MF_E_NO_EVENTS_AVAILABLE) {
            return {};
        }
        if (FAILED(hr)) {
            return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
        }
        MediaEventType type = MEUnknown;
        if (FAILED(event->GetType(&type))) {
            continue;
        }
        HRESULT status = S_OK;
        if (SUCCEEDED(event->GetStatus(&status)) && FAILED(status)) {
            // ハードウェアのエンコーダーの中の失敗（デバイスの喪失など）はイベントで届く。
            return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
        }
        if (type == METransformNeedInput) {
            ++need_input_;
        } else if (type == METransformHaveOutput) {
            if (auto pulled = pull_one(out); !pulled) {
                return common::make_unexpected(pulled.error());
            }
        }
    }
}

common::Result<bool, VideoIoError> MfH264Encoder::pull_one(
    std::vector<video::EncodedVideoFrame>& out) {
    // 形式が変わったら設定し直して取り出し直す。続けて変わり続けることはないので、数回で諦める。
    constexpr int kMaxStreamChanges = 4;
    for (int attempt = 0; attempt < kMaxStreamChanges; ++attempt) {
        MfOutputSample sample;
        HRESULT error = S_OK;
        switch (pull_mft_output(*parts_.transform, sample, error)) {
            case MfPullStatus::kOutput: {
                if (sample.data.empty()) {
                    return true;
                }
                video::EncodedVideoFrame frame;
                frame.idr = sample.clean_point;
                if (frame.idr && !contains_sps(sample.data)) {
                    frame.data = sequence_header_;
                }
                frame.data.insert(frame.data.end(), sample.data.begin(), sample.data.end());
                frame.timestamp = mf_time_to_samples(sample.time);
                out.push_back(std::move(frame));
                return true;
            }
            case MfPullStatus::kNeedMoreInput:
                return false;
            case MfPullStatus::kStreamChanged: {
                winrt::com_ptr<IMFMediaType> type;
                if (FAILED(parts_.transform->GetOutputAvailableType(0, 0, type.put())) ||
                    FAILED(parts_.transform->SetOutputType(0, type.get(), 0))) {
                    return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
                }
                refresh_sequence_header();
                break;
            }
            case MfPullStatus::kFailed:
                return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
        }
    }
    return common::make_unexpected(VideoIoError::kEncodeFailed);
}

void MfH264Encoder::refresh_sequence_header() {
    winrt::com_ptr<IMFMediaType> type;
    UINT32 size = 0;
    if (FAILED(parts_.transform->GetOutputCurrentType(0, type.put())) ||
        FAILED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size)) || size == 0) {
        return;
    }
    std::vector<std::uint8_t> header(size);
    if (SUCCEEDED(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), size, nullptr))) {
        sequence_header_ = std::move(header);
    }
}

}  // namespace vocroz::video_io
