// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の VideoEncoder。渡したフレームをすぐに 1 枚の圧縮フレームとして返す（遅れなし）。
// 圧縮フレームは H.264 の Annex B の形（IDR は区切り、SPS、PPS、IDR のスライス、それ以外は
// P のスライス）で、スライスの中身にフレームの番号（fake_frame_serial()）の下位 28 ビットを 7
// ビットずつ 4 バイトに入れる。
// 録画のファイルから、どのフレームが書かれたかを読み戻せるようにするため。
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "vocroz/video/ports/video_encoder.h"

#include "fakes/fake_frame_handle.h"

namespace vocroz::video {

/// 最初のフレームと、request_idr() の後のフレームを IDR にする。
class FakeVideoEncoder final : public VideoEncoder {
public:
    [[nodiscard]] common::Result<std::vector<EncodedVideoFrame>, VideoIoError> encode(
        const FrameRef& frame, std::int64_t timestamp) override {
        if (fail_with) {
            return common::make_unexpected(*fail_with);
        }
        timestamps.push_back(timestamp);
        if (timestamp_log != nullptr) {
            timestamp_log->push_back(timestamp);
        }
        EncodedVideoFrame out;
        out.timestamp = timestamp;
        out.idr = idr_requested_;
        idr_requested_ = false;
        if (out.idr) {
            // 区切り、SPS（High、レベル 4.0）、PPS。
            out.data = {0x00, 0x00, 0x00, 0x01, 0x09, 0xF0, 0x00, 0x00, 0x00, 0x01, 0x67,
                        0x64, 0x00, 0x28, 0xAC, 0x00, 0x00, 0x00, 0x01, 0x68, 0xEE, 0x3C};
        }
        out.data.insert(out.data.end(),
                        {0x00, 0x00, 0x00, 0x01, static_cast<std::uint8_t>(out.idr ? 0x65 : 0x41)});
        const auto serial = fake_frame_serial(frame);
        for (int shift = 21; shift >= 0; shift -= 7) {
            // 0 のバイトが続くと開始コードと区別できなくなるので、7
            // ビットずつに分けて上位のビットを立てる。
            out.data.push_back(static_cast<std::uint8_t>(0x80 | ((serial >> shift) & 0x7F)));
        }
        return std::vector<EncodedVideoFrame>{out};
    }

    void request_idr() override {
        idr_requested_ = true;
    }

    /// 渡されたタイムスタンプ（渡された順）。
    std::vector<std::int64_t> timestamps;
    /// encode() が返す失敗。
    std::optional<VideoIoError> fail_with;
    /// エンコーダーより長く生存する、タイムスタンプの記録先（null なら記録しない）。
    std::vector<std::int64_t>* timestamp_log = nullptr;

private:
    bool idr_requested_ = true;
};

}  // namespace vocroz::video
