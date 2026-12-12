// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画（VideoRecorder）のテストの組み立て。pa-engine のオーディオスレッドの代わりに共有メモリの
// リングへ音声とサンプル位置と QPC の組を書き、合成スレッドの代わりにフレームの待ち行列へ
// フレームを入れ、エンコードスレッドと書き出しスレッドの周期処理を順に呼ぶ。時刻は仮想の QPC で、
// 実時間を待たない。
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/audio_feed_writer.h"
#include "vocroz/video/composed_frame_queue.h"
#include "vocroz/video/video_recorder.h"
#include "vocroz/video/video_streamer.h"

#include "fakes/fake_frame_handle.h"
#include "fakes/fake_recording_encoder_factory.h"
#include "fakes/fake_recording_storage.h"
#include "fakes/fake_stream_publisher_factory.h"
#include "support/aligned_memory.h"

namespace vocroz::video::testing {

/// 仮想の QPC の 1 秒あたりの刻み数（Windows の QueryPerformanceFrequency と同じ 10 MHz）。
inline constexpr std::int64_t kRigQpcFrequency = 10'000'000;

/// 録画のテストの組み立て。
class RecordingRig {
public:
    /// 音声のサンプル位置ごとの値（L と R に同じ値を書く）。
    using AudioSignal = std::function<float(std::uint64_t position)>;
    /// フレームの番号ごとに、そのフレームを書くかどうか（false なら合成スレッドが捨てた扱い）。
    using FrameFilter = std::function<bool(std::uint64_t serial)>;

    RecordingRig()
        : memory_(AudioFeedRing::required_bytes()),
          ring_(AudioFeedRing::create(memory_.span()).value()),
          writer_(ring_, nullptr),
          reader_(AudioFeedRing::attach(memory_.span()).value()),
          recorder_(VideoRecorder::Ports{reader_, queue_, encoders_, storage_, &streamer_},
                    kRigQpcFrequency) {}

    /// 仮想の時間を進める。オーディオスレッドの 1 ブロックごとに、リングへ書き、合成の周期の
    /// 時刻になったらフレームを入れ、2 ブロックごとにエンコードスレッドの周期処理を呼ぶ。
    /// 外部出力の送信スレッドの仕事も、ブロックごとに済ませる。
    /// @param seconds 進める時間（秒）
    /// @param write   書き出しスレッドも動かす（false なら書き出しが止まった扱い）
    void run(double seconds, bool write = true) {
        const auto blocks = static_cast<std::uint64_t>(seconds * 48000.0 / kAudioFeedFramesPerSlot);
        for (std::uint64_t b = 0; b < blocks; ++b) {
            render_block();
            if (++block_counter_ % 2 == 0) {
                recorder_.encode_step(qpc());
            }
            while (write && recorder_.write_step()) {
            }
            while (streamer_.send_step()) {
            }
        }
    }

    /// 今の仮想の QPC。サンプル位置に、音声のデバイスの水晶のずれ（drift_ppm）を掛けて決める。
    [[nodiscard]] std::int64_t qpc() const {
        return qpc_of(position_);
    }

    /// サンプル位置を出す本当の QPC の時刻。
    [[nodiscard]] std::int64_t qpc_of(std::uint64_t position) const {
        const double seconds = static_cast<double>(position) / 48000.0 * (1.0 + drift_ppm * 1e-6);
        return qpc_origin + static_cast<std::int64_t>(seconds * kRigQpcFrequency);
    }

    /// QPC の時刻に出ているサンプル位置（本当の対応。合成した瞬間に映っていたものを決める）。
    [[nodiscard]] double position_at(std::int64_t qpc) const {
        const double seconds = static_cast<double>(qpc - qpc_origin) / kRigQpcFrequency;
        return seconds / (1.0 + drift_ppm * 1e-6) * 48000.0;
    }

    VideoRecorder& recorder() {
        return recorder_;
    }

    FakeRecordingEncoderFactory encoders_;
    FakeRecordingStorage storage_;
    ComposedFrameQueue queue_;
    /// エンコーダーを録画と共有する外部出力。
    FakeStreamPublisherFactory publishers_;
    VideoStreamer streamer_{VideoStreamer::Ports{publishers_}};
    AudioSignal signal = [](std::uint64_t) { return 0.0F; };
    FrameFilter frames = [](std::uint64_t) { return true; };
    /// 合成のフレームレート。
    std::int64_t fps = 30;
    /// 音声のデバイスの水晶と QPC の進み方のずれ（ppm）。
    double drift_ppm = 0.0;
    std::int64_t qpc_origin = 123'456'789;
    /// false にするとリングへ書かない（pa-engine が捨てた区間。サンプル位置と QPC の組も
    /// 書かれない）。
    bool feed_audio = true;
    /// サンプル位置と QPC の組を書く（false にすると写像ができない）。
    bool publish_anchor = true;
    /// サンプル位置と QPC の組の QPC に入れる揺れの幅（± この値の一様分布）。
    double anchor_jitter_qpc = 0.0;
    /// 合成したフレームの時刻（QPC）と番号。
    std::vector<std::pair<std::int64_t, std::uint64_t>> composed;

private:
    void render_block() {
        std::vector<float> left(kAudioFeedFramesPerSlot);
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] = signal(position_ + i);
        }
        audio_core::StreamBlockTiming timing{position_, std::nullopt};
        if (publish_anchor) {
            // オーディオスレッドが起きる時刻の揺れを、決まった並びの擬似乱数で入れる。
            jitter_state_ = jitter_state_ * 6364136223846793005ULL + 1442695040888963407ULL;
            const auto unit = static_cast<double>(jitter_state_ >> 11) / 9007199254740992.0;
            const auto jitter = static_cast<std::int64_t>((unit * 2.0 - 1.0) * anchor_jitter_qpc);
            timing.anchor = audio_core::SampleClockAnchor{position_, qpc() + jitter};
        }
        if (feed_audio) {
            writer_.push_stereo(timing, left, left);
        }
        position_ += kAudioFeedFramesPerSlot;
        // このブロックの間に来た合成の周期の時刻ごとに、フレームを入れる。
        while (next_frame_qpc() <= qpc()) {
            const auto at = next_frame_qpc();
            const auto serial = ++frame_serial_;
            if (frames(serial)) {
                composed.emplace_back(at, serial);
                static_cast<void>(
                    queue_.try_push(ComposedFrame{make_fake_frame(serial, {1920, 1080}), at}));
            }
        }
    }

    [[nodiscard]] std::int64_t next_frame_qpc() const {
        return qpc_origin + static_cast<std::int64_t>(frame_serial_ + 1) * kRigQpcFrequency / fps;
    }

    AlignedMemory memory_;
    AudioFeedRing ring_;
    AudioFeedWriter writer_;
    AudioFeedReader reader_;
    VideoRecorder recorder_;
    std::uint64_t position_ = 0;
    std::uint64_t block_counter_ = 0;
    std::uint64_t frame_serial_ = 0;
    std::uint64_t jitter_state_ = 1;
};

}  // namespace vocroz::video::testing
