// SPDX-License-Identifier: AGPL-3.0-only
//
// 直近の区間の遅着と欠損の割合の算出。

#include "vocroz/transport/playout_counters.h"

#include <algorithm>

namespace vocroz::transport {

namespace {

bool went_back(const PlayoutCounters& previous, const PlayoutCounters& current) noexcept {
    return current.frames_decoded < previous.frames_decoded ||
           current.frames_concealed < previous.frames_concealed ||
           current.frames_late < previous.frames_late ||
           current.frames_dropped_overflow < previous.frames_dropped_overflow;
}

}  // namespace

PlayoutLossRatios playout_loss_ratios(const PlayoutCounters& previous,
                                      const PlayoutCounters& current) noexcept {
    // カウンターが戻ったのはストリームを作り直したときなので、作り直してからの値をそのまま差分にする。
    const PlayoutCounters base = went_back(previous, current) ? PlayoutCounters{} : previous;
    const std::uint64_t decoded = current.frames_decoded - base.frames_decoded;
    const std::uint64_t concealed = current.frames_concealed - base.frames_concealed;
    const std::uint64_t late = (current.frames_late - base.frames_late) +
                               (current.frames_dropped_overflow - base.frames_dropped_overflow);
    const std::uint64_t played = decoded + concealed;
    if (played == 0) {
        // 溜めている間や途絶で無音にしている間は、割合の分母がない。
        return {};
    }
    // 遅れて届いたフレームは、その位置を PLC で補ったあとに捨てられる。
    // そのため補ったフレームのうち遅着の数を超える分だけを、届かなかったものとみなす。
    const std::uint64_t lost = concealed > late ? concealed - late : 0;
    const auto ratio = [played](std::uint64_t count) {
        // 深さの上限を超えて捨てた分は再生した数と関係なく数えるので、1 を超えうる。
        return std::min(1.0, static_cast<double>(count) / static_cast<double>(played));
    };
    return PlayoutLossRatios{.late = ratio(late), .loss = ratio(lost)};
}

}  // namespace vocroz::transport
