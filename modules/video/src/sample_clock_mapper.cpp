// SPDX-License-Identifier: AGPL-3.0-only
//
// sample_clock_mapper.h の実装。

#include "vocroz/video/sample_clock_mapper.h"

#include <cassert>
#include <cmath>

#include "vocroz/video/constants.h"

namespace vocroz::video {

std::int64_t LinearClockMap::to_sample_position(std::int64_t qpc) const noexcept {
    const double offset = static_cast<double>(qpc - origin_qpc);
    return std::llround(origin_sample + slope * offset);
}

std::optional<LinearClockMap> fit_clock_map(std::span<const ClockPoint> points) {
    if (points.size() < 2) {
        return std::nullopt;
    }
    // QPC は 10 MHz で数か月分の値になり、2 乗すると double の精度を超える。先頭の組からの差で
    // 平均と偏差を求め、桁落ちを避ける。
    const ClockPoint origin = points.front();
    double mean_x = 0.0;
    double mean_y = 0.0;
    for (const auto& p : points) {
        mean_x += static_cast<double>(p.qpc - origin.qpc);
        mean_y += static_cast<double>(p.sample_position - origin.sample_position);
    }
    const auto n = static_cast<double>(points.size());
    mean_x /= n;
    mean_y /= n;
    double sxx = 0.0;
    double sxy = 0.0;
    for (const auto& p : points) {
        const double dx = static_cast<double>(p.qpc - origin.qpc) - mean_x;
        const double dy = static_cast<double>(p.sample_position - origin.sample_position) - mean_y;
        sxx += dx * dx;
        sxy += dx * dy;
    }
    if (sxx <= 0.0) {
        return std::nullopt;
    }
    const double slope = sxy / sxx;
    // 直線は平均の点を通る。切片は先頭の組の QPC での値として持つ。
    const double origin_sample =
        static_cast<double>(origin.sample_position) + mean_y - slope * mean_x;
    return LinearClockMap{origin.qpc, origin_sample, slope};
}

SampleClockMapper::SampleClockMapper(std::int64_t qpc_frequency)
    : window_ticks_(qpc_frequency * kWindowSeconds) {
    assert(qpc_frequency > 0);
    points_.reserve(kMaxPoints);
}

void SampleClockMapper::add(ClockPoint point) {
    if (!points_.empty()) {
        const ClockPoint& last = points_.back();
        if (point == last) {
            return;
        }
        if (point.qpc <= last.qpc || point.sample_position < last.sample_position) {
            points_.clear();
        }
    }
    // 窓の外の古い組と、上限を超えた分を先頭から捨てる。
    std::size_t expired = 0;
    while (expired < points_.size() && point.qpc - points_[expired].qpc > window_ticks_) {
        ++expired;
    }
    if (points_.size() - expired >= kMaxPoints) {
        expired = points_.size() - kMaxPoints + 1;
    }
    points_.erase(points_.begin(), points_.begin() + static_cast<std::ptrdiff_t>(expired));
    points_.push_back(point);
}

std::optional<LinearClockMap> SampleClockMapper::mapping() const {
    return fit_clock_map(points_);
}

std::optional<std::int64_t> SampleClockMapper::to_sample_position(std::int64_t qpc) const {
    const auto map = mapping();
    if (!map) {
        return std::nullopt;
    }
    return map->to_sample_position(qpc);
}

}  // namespace vocroz::video
