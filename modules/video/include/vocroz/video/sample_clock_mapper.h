// SPDX-License-Identifier: AGPL-3.0-only
//
// QPC（QueryPerformanceCounter）の時刻から、エンジンのサンプルクロック（48 kHz のサンプル位置）
// への写像（docs/adr/0046-video-architecture.md の「A/V 同期」）。
//
// オーディオスレッドがブロックごとに書く「サンプル位置と QPC の組」を集め、直近 2 秒分から
// 1 次の写像（傾きと切片）を最小二乗で求める。オーディオデバイスの水晶と QPC の進み方のずれ
// （ドリフト）を傾きで吸収し、ブロックごとの処理の揺れ（ジッター）を平均でならすため。
// 映像のフレームのタイムスタンプは、合成した時刻（QPC）をこの写像でサンプル位置にしたものにする。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vocroz::video {

/// サンプル位置と、そのブロックの処理の始めの QPC の組。
struct ClockPoint {
    std::int64_t qpc = 0;
    std::int64_t sample_position = 0;

    friend bool operator==(const ClockPoint&, const ClockPoint&) = default;
};

/// QPC からサンプル位置への 1 次の写像。sample = origin_sample + slope × (qpc - origin_qpc)。
/// 桁落ちを避けるため、基準の組（origin）からの差で表す。
struct LinearClockMap {
    std::int64_t origin_qpc = 0;
    double origin_sample = 0.0;
    /// QPC の 1 刻みあたりのサンプル数。
    double slope = 0.0;

    /// QPC の時刻をサンプル位置にする（最も近い整数に丸める）。
    [[nodiscard]] std::int64_t to_sample_position(std::int64_t qpc) const noexcept;

    friend bool operator==(const LinearClockMap&, const LinearClockMap&) = default;
};

/// 組の並びに最小二乗で直線を当てはめる。
/// @param points QPC の昇順の組
/// @return 写像。組が 2 つ未満か、QPC がすべて同じなら std::nullopt
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::optional<LinearClockMap> fit_clock_map(std::span<const ClockPoint> points);

/// 直近の組から写像を保つ。
/// サンプル位置か QPC が戻った組（pa-engine の起動し直し、サンプルクロックの振り直し）が来たら、
/// それまでの組を捨てて数え直す。前の時間軸の組を混ぜると、写像が大きくずれるため。
/// スレッド安全性: 1 つのスレッドからだけ使う（pa-video のエンコードスレッドが組を足し、
/// 合成スレッドへは写像の値をコピーして渡す）。
class SampleClockMapper {
public:
    /// 組を保つ時間（秒）。ドリフトの傾きは秒単位ではほぼ変わらないので、ジッターをならせる
    /// 長さで、エンジンの起動し直しの後に早く追い付ける長さにする。
    static constexpr std::int64_t kWindowSeconds = 2;

    /// 保つ組の上限。5 ms ごとに読む組（2 秒で 400）に余裕を持たせ、メモリは構築時に確保する。
    static constexpr std::size_t kMaxPoints = 2048;

    /// @param qpc_frequency QPC の 1 秒あたりの刻み数（QueryPerformanceFrequency）。正の値
    explicit SampleClockMapper(std::int64_t qpc_frequency);

    /// 組を足す。前の組と同じ組は捨てる。
    void add(ClockPoint point);

    /// 今の写像。組が 2 つ未満なら std::nullopt。
    [[nodiscard]] std::optional<LinearClockMap> mapping() const;

    /// QPC の時刻をサンプル位置にする。
    /// @return 写像がまだなければ std::nullopt
    [[nodiscard]] std::optional<std::int64_t> to_sample_position(std::int64_t qpc) const;

    /// 保っている組の数。
    [[nodiscard]] std::size_t size() const noexcept {
        return points_.size();
    }

private:
    std::int64_t window_ticks_;
    std::vector<ClockPoint> points_;
};

}  // namespace vocroz::video
