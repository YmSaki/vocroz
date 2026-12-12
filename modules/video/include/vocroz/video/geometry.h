// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の合成で使う大きさと矩形の値型。
// レイヤーの位置と大きさは、キャンバスの大きさを 1 とする相対値で表す。合成の大きさ（1080p と
// 720p）を切り替えても、同じ配置のまま描けるようにするため。画素で表すのは合成の計画
// （composition_plan.h）の出力だけにする。
#pragma once

#include <cstdint>

namespace vocroz::video {

/// 画素の大きさ（フレームとキャンバス）。
struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend bool operator==(const Size&, const Size&) = default;
};

/// 矩形。単位は使う場所で決まる（レイヤーではキャンバスの相対値、合成の計画では画素）。
/// x と y は左上の角。
struct Rect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    friend bool operator==(const Rect&, const Rect&) = default;
};

/// ソースのフレームの四辺から切り取る量。フレームの幅か高さを 1 とする相対値で、
/// ソースの解像度が変わっても（ウィンドウの大きさを変えたなど）同じ部分を切り取れるようにする。
struct CropInsets {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;

    friend bool operator==(const CropInsets&, const CropInsets&) = default;
};

}  // namespace vocroz::video
