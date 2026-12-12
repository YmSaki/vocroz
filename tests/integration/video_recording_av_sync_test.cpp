// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画の映像と音声の同期の結合テスト（docs/adr/0046-video-architecture.md の「A/V
// 同期」の許容値）。 A/V 同期の試験パターン（tests/tools/av-sync）の光とクリックを、pa-engine
// のオーディオスレッドの
// 代わりに共有メモリのリングへ、合成スレッドの代わりにフレームの待ち行列へ入れ、pa-video の録画
// （video::VideoRecorder）で録画ファイルにする。ファイルを読み戻し、光ったフレームの表示時刻と
// クリックの時刻の差を、計測ツールと同じ検出と集計で測る。
//
// 音声のデバイスの水晶と QPC のずれ（ドリフト）、オーディオスレッドの起きる時刻の揺れ、
// エンコーダーの待ち行列で捨てたフレーム、pa-engine がリングに入れられずに捨てた音声を入れる。
// エンコーダーは圧縮しないフェイクで、フレームの番号と音声のサンプルをそのままファイルに書く。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/fmp4_reader.h"
#include "vocroz/video/video_recorder.h"

#include "av_sync_detector.h"
#include "av_sync_pattern.h"
#include "support/recording_rig.h"

namespace vocroz {
namespace {

using video::testing::RecordingRig;

constexpr const char* kPath = "/media/20261212-101500/01-Program.mp4";
// パターンの時刻 0 のエンジンのサンプル位置（録画を始めた後）。
constexpr std::uint64_t kPatternOrigin = 48'000;
constexpr double kSamplesPerMs = 48.0;

// フェイクのエンコーダーが映像のサンプルに書いたフレームの番号を読む（長さの欄 4 バイトと
// NAL ヘッダーの後の 4 バイトに 7 ビットずつ）。
std::uint64_t serial_of(const std::vector<std::uint8_t>& file, const video::Fmp4SampleInfo& s) {
    std::uint64_t serial = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        serial = (serial << 7) | (file[s.offset + 5 + i] & 0x7F);
    }
    return serial;
}

struct Measured {
    std::vector<double> flashes_ms;
    std::vector<double> clicks_ms;
};

// 録画ファイルから、光ったフレームの表示時刻とクリックの時刻を測る。
Measured measure(const RecordingRig& rig, const std::vector<std::uint8_t>& file,
                 const tools::AvSyncPattern& pattern) {
    const auto timeline = video::read_fmp4_timeline(file.size(), video::make_memory_read_at(file));
    EXPECT_TRUE(timeline);
    const auto* v = timeline.value().find(video::kFmp4VideoHandler);
    const auto* a = timeline.value().find(video::kFmp4SoundHandler);
    // フレームの番号から、合成した瞬間（QPC）に出ていた音声の位置を求め、そのときパターンが
    // 光っていたかを決める（カメラが画面を写した明るさの代わり）。
    std::map<std::uint64_t, std::int64_t> composed;
    for (const auto& [qpc, serial] : rig.composed) {
        composed.emplace(serial, qpc);
    }
    const auto events = tools::event_times_ms(pattern);
    std::vector<std::uint8_t> lumas;
    std::vector<double> frame_ms;
    for (const auto& sample : v->samples) {
        const double pattern_ms =
            (rig.position_at(composed.at(serial_of(file, sample))) - kPatternOrigin) /
            kSamplesPerMs;
        const bool lit = std::any_of(events.begin(), events.end(), [&](std::int64_t e) {
            return pattern_ms >= static_cast<double>(e) &&
                   pattern_ms < static_cast<double>(e + pattern.flash_ms);
        });
        lumas.push_back(lit ? 255 : 0);
        frame_ms.push_back(
            static_cast<double>(static_cast<std::int64_t>(sample.decode_time) - v->media_start) /
            kSamplesPerMs);
    }
    // 音声のサンプル（インターリーブの float）を表示の順に並べ、先頭の遅れの分を飛ばす。
    std::vector<float> mono;
    std::int64_t media = static_cast<std::int64_t>(a->samples.front().decode_time);
    for (const auto& sample : a->samples) {
        for (std::uint32_t n = 0; n < sample.duration; ++n, ++media) {
            if (media < a->media_start) {
                continue;
            }
            float left = 0.0F;
            std::memcpy(&left, file.data() + sample.offset + n * 2 * sizeof(float), sizeof(float));
            mono.push_back(left);
        }
    }
    const tools::AvSyncDetectorSettings settings;
    return Measured{tools::detect_video_onsets_at_ms(lumas, frame_ms, settings),
                    tools::detect_audio_onsets_ms(mono, 48'000, settings)};
}

TEST(VideoRecordingAvSyncTest, OffsetsStayWithinToleranceOverOneMinute) {
    tools::AvSyncPattern pattern;
    pattern.fps = 60;
    pattern.seconds = 64;
    ASSERT_TRUE(tools::validate(pattern));
    const auto audio = tools::generate_audio(pattern);

    RecordingRig rig;
    rig.fps = 60;
    // 音声のデバイスの水晶が QPC より 80 ppm 速く、オーディオスレッドの起きる時刻が ±0.5 ms
    // 揺れる。
    rig.drift_ppm = 80.0;
    rig.anchor_jitter_qpc = 0.0005 * video::testing::kRigQpcFrequency;
    rig.encoders_.priming = 1024;
    rig.signal = [&audio](std::uint64_t position) {
        if (position < kPatternOrigin || position - kPatternOrigin >= audio.size()) {
            return 0.0F;
        }
        return audio[position - kPatternOrigin];
    };
    // エンコーダーの待ち行列が詰まって、合成したフレームを 97 枚に 1 枚捨てる。
    rig.frames = [](std::uint64_t serial) { return serial % 97 != 0; };

    rig.run(0.5);
    rig.recorder().start(kPath, video::VideoCanvas{1920, 1080, 60});
    rig.run(30.4);
    // pa-video が遅れ、pa-engine がリングに入れられずに音声を 100 ms 捨てた（クリックのない区間）。
    rig.feed_audio = false;
    rig.run(0.1);
    rig.feed_audio = true;
    rig.run(34.0);
    rig.recorder().stop();
    rig.run(0.2);
    ASSERT_TRUE(rig.storage_.files.contains(kPath));
    const auto& file = rig.storage_.files.at(kPath)->bytes;

    const auto measured = measure(rig, file, pattern);
    const auto report = tools::pair_onsets(measured.flashes_ms, measured.clicks_ms, {});
    const auto stats = tools::summarize(report.offsets_ms);
    EXPECT_GE(stats.count, 60U);
    EXPECT_EQ(report.unmatched_video, 0U);
    EXPECT_EQ(report.unmatched_audio, 0U);
    // 許容値: 中央値 ±20 ms、絶対値の 95 パーセンタイル 40 ms（60 fps の 1
    // フレームの量子化を含む）。
    EXPECT_LE(std::abs(stats.median_ms), 20.0);
    EXPECT_LE(stats.p95_abs_ms, 40.0);
    // 最初と最後の 10 回の中央値の差が 1 フレーム以内（ドリフトで広がらない）。
    const std::vector<double> head(report.offsets_ms.begin(), report.offsets_ms.begin() + 10);
    const std::vector<double> tail(report.offsets_ms.end() - 10, report.offsets_ms.end());
    EXPECT_LE(std::abs(tools::summarize(head).median_ms - tools::summarize(tail).median_ms),
              1000.0 / 60.0);
    // 許容値より厳しい、このテストの組み立てから決まる範囲。光ったフレームは光り始めの後に
    // 合成したものなので、映像が音より先に出ることはない（ずれは 0 以下。ジッターの分だけ余裕を
    // 見る）。遅れは 1 フレームの量子化と、捨てたフレームで光り始めの 1 枚を失った分の 2 フレーム
    // まで。許容値の中でも、時刻の写し方が数 ms ずれればここで分かる。
    constexpr double kFrameMs = 1000.0 / 60.0;
    constexpr double kJitterMarginMs = 2.0;
    EXPECT_LE(stats.max_ms, kJitterMarginMs);
    EXPECT_GE(stats.min_ms, -2.0 * kFrameMs - kJitterMarginMs);
    EXPECT_GT(rig.recorder().stats().silence_frames, 4000U);
}

}  // namespace
}  // namespace vocroz
