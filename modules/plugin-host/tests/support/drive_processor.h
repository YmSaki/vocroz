// SPDX-License-Identifier: AGPL-3.0-only
//
// 別のスレッドか別のプロセスのホストにつないだ IsolatedPluginProcessor を、オーディオスレッドの
// 代わりに実時間で回すテストの補助。ホストが返すまで少し待ちながら、一定の値（1.0）の入力を流す。
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <thread>
#include <vector>

#include "vocroz/audio_core/constants.h"
#include "vocroz/audio_core/ports/plugin_processor.h"

namespace vocroz::plugin_host {

/// 回した結果。
struct DriveResult {
    bool saw_expected = false;  ///< 全サンプルが期待した値のブロックがあった
    bool failed = false;        ///< 処理が kFailed を返した
    std::size_t blocks = 0;     ///< 回したブロックの数
};

/// 値 1.0 のステレオの入力を 1 ブロックずつ流し、出力が全サンプル expected になるブロックを待つ。
/// @param processor 回す処理
/// @param expected  期待する出力の値
/// @param max_blocks 回すブロックの上限
/// @param stop_on_failure true なら kFailed を返したところで止める
/// @param keep_going_after_expected true なら期待した値を見ても max_blocks まで回す
inline DriveResult drive_processor(audio_core::PluginProcessor& processor, float expected,
                                   std::size_t max_blocks, bool stop_on_failure = true,
                                   bool keep_going_after_expected = false) {
    // ホストが 1 ブロックを処理して返すのに十分な間隔。実時間のブロックの周期（約 2.67 ms）に近い。
    constexpr std::chrono::milliseconds kBlockInterval{2};
    DriveResult result;
    std::vector<float> left(audio_core::kBlockSize);
    std::vector<float> right(audio_core::kBlockSize);
    for (; result.blocks < max_blocks; ++result.blocks) {
        left.assign(left.size(), 1.0F);
        right.assign(right.size(), 1.0F);
        std::array<float*, 2> channels = {left.data(), right.data()};
        audio_core::PluginProcessContext context;
        context.channels = channels;
        context.frames = left.size();
        const auto status = processor.process(context);
        if (status == audio_core::PluginProcessStatus::kFailed) {
            result.failed = true;
            if (stop_on_failure) {
                break;
            }
        } else {
            bool all = true;
            for (std::size_t i = 0; i < left.size(); ++i) {
                all = all && left[i] == expected && right[i] == expected;
            }
            result.saw_expected = result.saw_expected || all;
            if (all && !keep_going_after_expected) {
                ++result.blocks;
                break;
            }
        }
        std::this_thread::sleep_for(kBlockInterval);
    }
    return result;
}

}  // namespace vocroz::plugin_host
