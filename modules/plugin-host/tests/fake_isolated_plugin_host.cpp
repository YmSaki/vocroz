// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の、別プロセスのプラグインのホストの代わり。pa-engine が作った共有メモリと合図を開き、
// ゲインを掛けるプラグイン（FakePluginProcessor）で依頼を処理する。指定に応じて、途中で落ちる、
// 止まる、プラグインが失敗する、を再現する。
//
// 使い方: fake_isolated_plugin_host <共有メモリの名前> <合図の名前> <振る舞い> [ブロック数]
//   振る舞い: normal（処理し続ける）、crash（ブロック数を処理したら異常終了する）、
//             hang（ブロック数を処理したら処理をやめて止まる）、fail（ブロック数の後にプラグインが失敗する）
// つないだら標準出力に "ready" の行を書く。標準入力が閉じたら終わる（normal のとき）。

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_block_server.h"

#include "fakes/fake_plugin_processor.h"

namespace {

using namespace vocroz;

constexpr float kGain = 0.5F;

int run(std::string_view memory_name, std::string_view signal_name, std::string_view mode,
        std::size_t blocks) {
    auto memory = plugin_host::make_shared_block_memory(
        memory_name, plugin_host::IsolatedBlockChannel::required_bytes(),
        plugin_host::SharedObjectMode::kOpen);
    auto signal = plugin_host::make_block_signal(signal_name, plugin_host::SharedObjectMode::kOpen);
    if (!memory || !signal) {
        std::fprintf(stderr, "cannot open shared objects\n");
        return 2;
    }
    auto channel = plugin_host::IsolatedBlockChannel::attach(memory.value()->bytes());
    if (!channel) {
        std::fprintf(stderr, "cannot attach\n");
        return 3;
    }
    audio_core::FakePluginProcessor plugin({2, 2}, 0, kGain);
    if (mode == "fail") {
        plugin.fail_after(blocks);
    }
    plugin_host::IsolatedBlockServer server(channel.value(), plugin);
    std::printf("ready\n");
    std::fflush(stdout);

    // 標準入力が閉じたら（親が終わったら）止める。
    std::atomic<bool> stop{false};
    std::thread watcher([&stop] {
        while (std::getchar() != EOF) {
        }
        stop.store(true);
    });
    watcher.detach();

    std::size_t served = 0;
    while (!stop.load()) {
        (void)signal.value()->wait_for(std::chrono::milliseconds(50));
        if (server.serve_pending()) {
            ++served;
        }
        if (served >= blocks && mode == "crash") {
            std::abort();
        }
        if (served >= blocks && mode == "hang") {
            while (!stop.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr,
                     "usage: fake_isolated_plugin_host <memory> <signal> <mode> [blocks]\n");
        return 1;
    }
    const std::size_t blocks = argc >= 5 ? std::strtoull(argv[4], nullptr, 10) : 0;
    return run(argv[1], argv[2], argv[3], blocks);
}
