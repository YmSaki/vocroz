// SPDX-License-Identifier: AGPL-3.0-only
//
// 再生ストリームの累計のカウンターと、直近の区間の遅着と欠損の割合の算出。
// 音切れの原因が「遅れて届いた」（目標レイテンシーを伸ばせば直る）のか、
// 「届かなかった」（伸ばしても直らず、回線を見直す必要がある）のかをオペレーターが
// 見分けられるよう、回線の実測値として画面に出す（docs/adr/0037-latency-target-and-link-stats.md）。
#pragma once

#include <cstdint>
#include <optional>

namespace vocroz::transport {

/// 再生ストリームの累計のカウンター。PlayoutStream::counters() が返す。
/// 値はストリームを作ってからの累計で、減らない（ストリームを作り直すと 0 から数え直す）。
struct PlayoutCounters {
    std::uint64_t frames_decoded = 0;    ///< デコードして再生したフレーム
    std::uint64_t frames_concealed = 0;  ///< PLC で補って再生したフレーム
    std::uint64_t frames_late = 0;       ///< 再生位置より古くて捨てたフレーム
    std::uint64_t frames_dropped_overflow = 0;  ///< 深さが上限を超えて捨てたフレーム
    friend bool operator==(const PlayoutCounters&, const PlayoutCounters&) = default;
};

/// 直近の区間の遅着と欠損の割合（0〜1）。再生したフレームの数に対する割合。
struct PlayoutLossRatios {
    /// 遅着の割合。届いたが間に合わずに捨てたフレーム（再生位置より古いものと、
    /// 深さの上限を超えたもの）。区間に再生したフレームがなければ std::nullopt
    std::optional<double> late;
    /// 欠損の割合。PLC で補ったフレームのうち、遅着で説明できないもの（届かなかったもの）。
    /// 区間に再生したフレームがなければ std::nullopt
    std::optional<double> loss;
    friend bool operator==(const PlayoutLossRatios&, const PlayoutLossRatios&) = default;
};

/// 2 つの時点のカウンターの差分から、その区間の遅着と欠損の割合を求める。
/// @param previous 区間の始まりのカウンター。まだないとき（最初の区間）は既定値（すべて 0）
/// @param current  区間の終わりのカウンター
/// @return 区間の割合。どちらも 0〜1 に収める。区間に再生したフレームがなければどちらも
/// std::nullopt。current のどれかが previous より小さいとき（ストリームを作り直して
/// カウンターが 0 に戻った）は、current を作り直してからの区間の値とみなして求める
/// スレッド安全性: 純粋関数なので、どのスレッドからも呼び出し可能。
[[nodiscard]] PlayoutLossRatios playout_loss_ratios(const PlayoutCounters& previous,
                                                    const PlayoutCounters& current) noexcept;

}  // namespace vocroz::transport
