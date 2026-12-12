// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のフレームを捨てる規則（docs/adr/0046-video-architecture.md の「フレームを捨てる規則」）。
// どの場所でも、待つ代わりに捨てる。CPU と GPU が足りないときに映像の処理が音声の処理を待たせない
// （音声最優先の原則）ため。規則は純粋関数にし、pa-video の各スレッドはこれを呼んで決める。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "vocroz/video/constants.h"

namespace vocroz::video {

/// 合成の周期を決める時刻の基準。周期 k の時刻は origin + k × frequency / fps（QPC の刻み）。
/// 整数で割り切れない周期（1/30 秒など）でも、周期の時刻を誤差を溜めずに求めるため。
struct CompositionClock {
    std::int64_t origin_qpc = 0;
    /// QPC の 1 秒あたりの刻み数。
    std::int64_t qpc_frequency = 0;
    std::uint32_t fps = 30;

    /// 周期 index の時刻（QPC）。
    [[nodiscard]] std::int64_t tick_time(std::int64_t index) const noexcept;
};

/// 合成スレッドが起きたときの判断。
struct CompositionTick {
    /// 今合成する周期。まだ次の周期の時刻でなければ std::nullopt。
    std::optional<std::int64_t> compose_index;
    /// 遅れて飛ばした周期の数。
    std::uint64_t skipped = 0;
    /// 次に待つ周期。
    std::int64_t next_index = 0;

    friend bool operator==(const CompositionTick&, const CompositionTick&) = default;
};

/// 外部出力の送信の判断。
struct PublishDecision {
    /// このフレームを送る。
    bool send = false;
    /// 次の IDR フレームまで捨て続ける。
    bool dropping_until_idr = false;

    friend bool operator==(const PublishDecision&, const PublishDecision&) = default;
};

/// フレームを捨てる規則。
/// スレッド安全性: すべて純粋関数で、どのスレッドからも呼び出し可能。
struct FrameDropPolicy {
    /// エンコーダーの入力の待ち行列の長さ（フレーム）。
    static constexpr std::size_t kEncoderQueueFrames = 2;
    /// 録画の書き出しの待ち行列の上限（kVideoTimescale の刻み、4 秒分）。
    static constexpr std::int64_t kRecordingBacklogLimit = 4 * kVideoTimescale;

    /// 合成スレッドが起きたときに、どの周期を合成し、何周期飛ばすかを決める。
    /// 時刻になった周期のうち最も新しいものだけを合成し、それより前の遅れた周期は飛ばす
    /// （遅れを取り戻すために続けて合成しない）。
    /// @param clock      周期の基準
    /// @param next_index 次に合成するはずだった周期
    /// @param now        今の QPC
    [[nodiscard]] static CompositionTick plan_tick(const CompositionClock& clock,
                                                   std::int64_t next_index,
                                                   std::int64_t now) noexcept;

    /// エンコーダーの待ち行列にフレームを入れてよいか。いっぱいなら合成したフレームを捨てる
    /// （コンテナでは直前のフレームの長さを延ばす）。
    /// @param queued 待ち行列のフレームの数
    [[nodiscard]] static bool admit_encoder_frame(std::size_t queued) noexcept;

    /// 録画の書き出しが追い付いていない（録画を止めて WRITE_STALLED で知らせる）か。
    /// @param backlog 書き出しの待ち行列の長さ（kVideoTimescale の刻み）
    [[nodiscard]] static bool recording_stalled(std::int64_t backlog) noexcept;

    /// 外部出力にフレームを送るかを決める。送信のバッファがいっぱいなら、次の IDR フレームまでの
    /// フレームを捨てる（途中のフレームだけを送っても受信側で復号できないため）。
    /// @param dropping_until_idr 前のフレームまでで、IDR フレームを待って捨てている
    /// @param is_idr             このフレームが IDR フレーム
    /// @param buffer_full        送信のバッファがいっぱい
    [[nodiscard]] static PublishDecision decide_publish(bool dropping_until_idr, bool is_idr,
                                                        bool buffer_full) noexcept;
};

}  // namespace vocroz::video
