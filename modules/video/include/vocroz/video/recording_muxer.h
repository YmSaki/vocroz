// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルの中身を、圧縮した映像と音声から組み立てる（docs/adr/0046-video-architecture.md の
// 「A/V 同期」「コンテナと異常終了からの復旧」「フレームを捨てる規則」）。
//
// - 映像と音声のタイムスタンプは、どちらもエンジンのサンプル位置（kVideoTimescale の刻み）。
//   録画の最初の IDR フレームの位置を 0 とするメディアの時間にして書く
// - 最初の IDR フレーム（SPS と PPS を含むもの）が来るまでの映像は捨てる。そのフレームで
//   ファイルの頭（ftyp と moov）を作る
// - IDR フレームが来るたびに、その前までの映像と、その位置より前の音声を 1 つのフラグメントに
//   する。エンコーダーは 1 秒ごとに IDR を出すので、フラグメントは 1 秒になり、異常終了で失うのは
//   書きかけの最後の 1 秒だけになる
// - 映像のフレームの長さは次のフレームまでの間隔にする。エンコーダーの待ち行列で捨てたフレームの
//   分は、直前のフレームの長さが延びる（時間軸を保つ）
// - タイムスタンプが前のフレーム以下の映像（写像の揺れ）は捨てて数える。MP4 のサンプルの長さは
//   正の値でなければならないため
// - 音声は、エンコーダーの先頭の遅れ（priming）の分を足したメディアの時間で書き、編集リストで
//   その分を飛ばす。録画の始まりより前の音声は捨てる
//
// OS に依存しないので、Linux の CI で単体テストする。
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/constants.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/ports/audio_encoder.h"
#include "vocroz/video/ports/video_encoder.h"

namespace vocroz::video {

namespace wire {
class Fmp4Writer;
}  // namespace wire

/// 録画の設定。
struct RecordingMuxerSettings {
    /// 映像の大きさ（キャンバス）。
    Size size;
    /// フレームレート。最後のフレームの長さに使う。
    std::uint32_t fps = 30;
    /// 映像と音声のビットレート（bps）。ファイルの頭に書く。
    std::uint32_t video_bitrate = 0;
    std::uint32_t audio_bitrate = 0;
    /// 音声のエンコーダーの先頭の遅れ（サンプル）。
    std::uint32_t audio_priming = 0;
};

/// 書き出すバイト列のかたまり。
struct RecordingChunk {
    std::vector<std::uint8_t> bytes;
    /// このかたまりが運ぶ映像の長さ（kVideoTimescale の刻み）。書き出しの遅れの判定に使う。
    std::int64_t duration = 0;
};

/// 組み立ての観測値（累計）。
struct RecordingMuxerStats {
    /// 書いた映像と音声のサンプル。
    std::uint64_t video_samples = 0;
    std::uint64_t audio_samples = 0;
    /// 書いたフラグメント。
    std::uint64_t fragments = 0;
    /// 書かずに捨てた映像のフレーム（最初の IDR より前、タイムスタンプが進まない、空）。
    std::uint64_t dropped_video = 0;
    /// 書かずに捨てた音声のフレーム（録画の始まりより前、重なり、溜めすぎ）。
    std::uint64_t dropped_audio = 0;

    friend bool operator==(const RecordingMuxerStats&, const RecordingMuxerStats&) = default;
};

/// 組み立ての失敗。
enum class RecordingMuxError {
    /// IDR フレームが来ないまま、1 つのフラグメントに入れられる長さを超えた（エンコーダーが
    /// IDR の求めに応えない）。
    kFragmentTooLong,
};

/// 録画のファイルの中身の組み立て。
/// スレッド安全性: 1 つのスレッド（pa-video のエンコードスレッド）からだけ使う。
class RecordingMuxer {
public:
    /// IDR が来ないまま溜めてよい長さ（秒）。エンコーダーの IDR の間隔（1 秒）に余裕を見て、
    /// フラグメントが長くなりすぎて異常終了で失う量が増えないようにする。
    static constexpr std::int64_t kMaxFragmentSeconds = 4;
    /// 映像が来ないまま溜めてよい音声の長さ（秒）。超えたら古いものから捨てる。
    static constexpr std::int64_t kMaxPendingAudioSeconds = 10;

    explicit RecordingMuxer(RecordingMuxerSettings settings);
    RecordingMuxer(const RecordingMuxer&) = delete;
    RecordingMuxer& operator=(const RecordingMuxer&) = delete;
    ~RecordingMuxer();

    /// 映像の圧縮フレームを足す。
    /// @return 書き出すかたまり（最初の IDR ではファイルの頭、以後の IDR では前のフラグメント）。
    ///         なければ std::nullopt。IDR が来ないまま長くなりすぎたら kFragmentTooLong
    [[nodiscard]] common::Result<std::optional<RecordingChunk>, RecordingMuxError> add_video(
        const EncodedVideoFrame& frame);

    /// 音声の圧縮フレームを足す。次のフラグメントを作るまで溜める。
    void add_audio(const EncodedAudioFrame& frame);

    /// 残りを最後のフラグメントにし、索引（mfra）を足して終える。以後は何も足さない。
    /// @return 書き出すかたまり。まだ何も書いていなければ（最初の IDR が来ていない）std::nullopt
    [[nodiscard]] std::optional<RecordingChunk> finish();

    /// 録画の始まり（最初の IDR フレームのタイムスタンプ）。まだ始まっていなければ std::nullopt。
    [[nodiscard]] std::optional<std::int64_t> start_position() const noexcept {
        return start_;
    }

    /// 観測値。
    [[nodiscard]] const RecordingMuxerStats& stats() const noexcept {
        return stats_;
    }

private:
    struct PendingVideo {
        std::vector<std::uint8_t> sample;
        std::int64_t timestamp = 0;
        bool idr = false;
    };
    struct PendingAudio {
        std::vector<std::uint8_t> data;
        std::int64_t timestamp = 0;
        std::uint32_t duration = 0;
    };

    /// 溜めた映像を 1 つのフラグメントにする。
    /// @param end 映像の終わりのタイムスタンプ（次の IDR）。std::nullopt なら最後のフレームの長さを
    ///            フレームレートから決め、溜めた音声をすべて入れる
    RecordingChunk flush(std::optional<std::int64_t> end);
    /// 録画の始まりより前と、書いた音声に重なる音声を捨てる。
    void drop_stale_audio();

    RecordingMuxerSettings settings_;
    std::unique_ptr<wire::Fmp4Writer> writer_;
    std::optional<std::int64_t> start_;
    std::optional<std::int64_t> last_video_timestamp_;
    /// 次に書く音声のメディアの時刻（書いた音声の終わり）。
    std::optional<std::int64_t> audio_end_;
    std::deque<PendingVideo> video_;
    std::deque<PendingAudio> audio_;
    std::int64_t pending_audio_duration_ = 0;
    RecordingMuxerStats stats_;
    bool finished_ = false;
};

/// 録画の音声の 1 ブロックの扱い（AudioFeedReader から読んだブロックを、エンコーダーに渡す前に
/// 決める）。録画の音声は途切れのない時間軸にするため、欠けた区間は無音で埋め、重なった部分は
/// 捨てる（docs/adr/0046-video-architecture.md の「録画と外部出力に使う音声の受け渡し」）。
struct RecordingAudioPlan {
    /// ブロックの前に足す無音のフレーム数（pa-engine がリングに入れられずに捨てた区間）。
    std::uint64_t silence_frames = 0;
    /// ブロックの先頭から捨てるフレーム数（録画の始まりより前か、もう渡した位置）。
    std::size_t skip_frames = 0;
    /// エンコーダーに渡すフレーム数（skip_frames の後ろから）。
    std::size_t take_frames = 0;
    /// 欠けた区間が上限より長い。時間軸を保てないので録画を止める（kEncodeFailed）。
    bool broken = false;

    friend bool operator==(const RecordingAudioPlan&, const RecordingAudioPlan&) = default;
};

/// 無音で埋める区間の上限（kVideoTimescale の刻み）。pa-video が止まっていた間に捨てられた区間は
/// 埋めて時間軸を保つが、これより長い飛びは共有メモリの破損などの異常とみなす。
inline constexpr std::uint64_t kMaxRecordingSilenceFrames = 60 * kVideoTimescale;

/// 録画の音声の 1 ブロックの扱いを決める。
/// @param expected    次にエンコーダーに渡すサンプル位置
/// @param first_sample ブロックの先頭のサンプル位置
/// @param frames      ブロックのフレーム数
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] RecordingAudioPlan plan_recording_audio(std::uint64_t expected,
                                                      std::uint64_t first_sample,
                                                      std::size_t frames) noexcept;

}  // namespace vocroz::video
