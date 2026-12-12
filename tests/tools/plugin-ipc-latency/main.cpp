// SPDX-License-Identifier: AGPL-3.0-only
//
// vocroz-plugin-ipc-latency: アウトオブプロセスのプラグインの受け渡し（共有メモリと合図）の
// 遅れを実機で計る試験ツール（docs/adr/0063-plugin-out-of-process.md、
// docs/testing/plugin-out-of-process.md）。製品と同じ IsolatedPluginProcessor と
// IsolatedBlockServer、製品と同じ OS の共有メモリと合図（Windows はイベント）を使う。
//
// 2 つのことを計る。
// 1. 往復: pa-engine 側が依頼して合図を送ってから、ホストが処理して返事の合図で pa-engine 側が
//    起きるまでの時間。同じブロックの中で結果を待つ方式（遅れを足さない方式）が成り立つかの判断に
//    使う。返事の合図はこのツールだけのもので、製品の pa-engine はホストを待たない。
// 2. 実時間の周期での取りこぼし: オーディオの周期（128 サンプル、約 2.67 ms）で process() を呼び、
//    ホストが 1 ブロック以内に返せなかったブロックの数。製品の方式（1
//    ブロック遅らせる）の余裕を見る。
//
// 使い方:
//   vocroz-plugin-ipc-latency [--blocks N] [--load-us U]
//       ホストを同じプロセスの別のスレッドで動かして計る
//   vocroz-plugin-ipc-latency engine --name NAME [--blocks N]
//   vocroz-plugin-ipc-latency host --name NAME [--load-us U]
//       ホストを別のプロセスで動かして計る（先に engine を起動し、別の端末で host を起動する）
// --load-us は、ホストのプラグインがブロックごとに使う CPU の時間（重いプラグインの代わり）。

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "vocroz/audio_core/constants.h"
#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_block_server.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

namespace {

using namespace vocroz;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kDefaultBlocks = 20'000;
// 1 ブロックの周期（48 kHz、128 サンプル）。
constexpr auto kBlockPeriod =
    std::chrono::nanoseconds(1'000'000'000LL * static_cast<long long>(audio_core::kBlockSize) /
                             static_cast<long long>(audio_core::kSampleRate));
// 往復を待つ上限。これを超えたら取りこぼしとして数え、次に進む。
constexpr auto kRoundTripTimeout = std::chrono::milliseconds(100);
// ホストがつながるのを待つ上限。
constexpr auto kAttachTimeout = std::chrono::seconds(60);

struct Options {
    enum class Role { kBoth, kEngine, kHost } role = Role::kBoth;
    std::string name;
    std::size_t blocks = kDefaultBlocks;
    std::chrono::microseconds load{0};
};

std::optional<Options> parse(int argc, char** argv) {
    Options options;
    int i = 1;
    if (argc > 1 && std::string_view(argv[1]) == "engine") {
        options.role = Options::Role::kEngine;
        ++i;
    } else if (argc > 1 && std::string_view(argv[1]) == "host") {
        options.role = Options::Role::kHost;
        ++i;
    }
    for (; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (i + 1 >= argc) {
            return std::nullopt;
        }
        const char* value = argv[++i];
        if (arg == "--name") {
            options.name = value;
        } else if (arg == "--blocks") {
            options.blocks = std::strtoull(value, nullptr, 10);
        } else if (arg == "--load-us") {
            options.load = std::chrono::microseconds(std::strtoll(value, nullptr, 10));
        } else {
            return std::nullopt;
        }
    }
    if (options.role != Options::Role::kBoth && options.name.empty()) {
        return std::nullopt;
    }
    if (options.name.empty()) {
        options.name = "ipc-latency-" + std::to_string(std::random_device{}());
    }
    return options;
}

// ブロックごとに決まった時間だけ CPU
// を使い、入力をそのまま返すプラグイン（重いプラグインの代わり）。
class LoadPlugin final : public audio_core::PluginProcessor {
public:
    explicit LoadPlugin(std::chrono::microseconds load) : load_(load) {}
    [[nodiscard]] audio_core::PluginBusLayout layout() const noexcept override {
        return {2, 2};
    }
    [[nodiscard]] std::size_t latency_samples() const noexcept override {
        return 0;
    }
    [[nodiscard]] audio_core::PluginProcessStatus process(
        const audio_core::PluginProcessContext& /*context*/) noexcept VOCROZ_NONBLOCKING override {
        const auto until = Clock::now() + load_;
        while (Clock::now() < until) {
        }
        return audio_core::PluginProcessStatus::kOk;
    }

private:
    std::chrono::microseconds load_;
};

std::string memory_name(const Options& options) {
    return options.name + "-mem";
}
std::string request_name(const Options& options) {
    return options.name + "-req";
}
std::string reply_name(const Options& options) {
    return options.name + "-rep";
}

// ホストの側。依頼を処理するたびに返事の合図を送る（往復を計るため）。
int run_host(const Options& options, const std::atomic<bool>& stop) {
    using plugin_host::SharedObjectMode;
    auto memory = plugin_host::make_shared_block_memory(
        memory_name(options), plugin_host::IsolatedBlockChannel::required_bytes(),
        SharedObjectMode::kOpen);
    auto request = plugin_host::make_block_signal(request_name(options), SharedObjectMode::kOpen);
    auto reply = plugin_host::make_block_signal(reply_name(options), SharedObjectMode::kOpen);
    if (!memory || !request || !reply) {
        std::fprintf(stderr, "host: cannot open shared objects (start engine first)\n");
        return 1;
    }
    auto channel = plugin_host::IsolatedBlockChannel::attach(memory.value()->bytes());
    if (!channel) {
        std::fprintf(stderr, "host: cannot attach\n");
        return 1;
    }
    LoadPlugin plugin(options.load);
    plugin_host::IsolatedBlockServer server(channel.value(), plugin);
    while (!stop.load()) {
        (void)request.value()->wait_for(plugin_host::kIsolatedServePollInterval);
        if (server.serve_pending()) {
            reply.value()->notify();
        }
    }
    return 0;
}

double percentile(std::vector<double>& values, double p) {
    if (values.empty()) {
        return 0.0;
    }
    const auto index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index),
                     values.end());
    return values[index];
}

// pa-engine の側。
int run_engine(const Options& options, bool separate_host) {
    using plugin_host::SharedObjectMode;
    auto memory = plugin_host::make_shared_block_memory(
        memory_name(options), plugin_host::IsolatedBlockChannel::required_bytes(),
        SharedObjectMode::kCreate);
    auto request = plugin_host::make_block_signal(request_name(options), SharedObjectMode::kCreate);
    auto reply = plugin_host::make_block_signal(reply_name(options), SharedObjectMode::kCreate);
    if (!memory || !request || !reply ||
        !plugin_host::IsolatedBlockChannel::create(memory.value()->bytes())) {
        std::fprintf(stderr, "engine: cannot create shared objects\n");
        return 1;
    }
    plugin_host::BlockSignal& reply_signal = *reply.value();
    auto created = plugin_host::IsolatedPluginProcessor::create(
        std::move(memory.value()), std::move(request.value()),
        {audio_core::PluginBusLayout{2, 2}, 0});
    if (!created) {
        std::fprintf(stderr, "engine: cannot create processor\n");
        return 1;
    }
    plugin_host::IsolatedPluginProcessor& processor = *created.value();
    if (separate_host) {
        std::printf("engine: waiting for host (vocroz-plugin-ipc-latency host --name %s)\n",
                    options.name.c_str());
        std::fflush(stdout);
    }

    std::array<std::vector<float>, 2> buffers = {std::vector<float>(audio_core::kBlockSize),
                                                 std::vector<float>(audio_core::kBlockSize)};
    std::array<float*, 2> channels = {buffers[0].data(), buffers[1].data()};
    audio_core::PluginProcessContext context;
    context.channels = channels;
    context.frames = audio_core::kBlockSize;

    // ホストがつながるまで、依頼を出しては返事を待つ。
    const auto attach_deadline = Clock::now() + kAttachTimeout;
    bool attached = false;
    while (!attached && Clock::now() < attach_deadline) {
        (void)processor.process(context);
        attached = reply_signal.wait_for(std::chrono::milliseconds(100));
    }
    if (!attached) {
        std::fprintf(stderr, "engine: host did not attach\n");
        return 1;
    }

    // 1. 往復。
    std::vector<double> round_trips_us;
    round_trips_us.reserve(options.blocks);
    std::size_t timeouts = 0;
    for (std::size_t i = 0; i < options.blocks; ++i) {
        const auto start = Clock::now();
        (void)processor.process(context);
        if (!reply_signal.wait_for(kRoundTripTimeout)) {
            ++timeouts;
            continue;
        }
        round_trips_us.push_back(
            std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    }
    const double period_us = std::chrono::duration<double, std::micro>(kBlockPeriod).count();
    const auto over = [&](double limit) {
        return std::count_if(round_trips_us.begin(), round_trips_us.end(),
                             [limit](double value) { return value > limit; });
    };
    std::vector<double> sorted = round_trips_us;
    std::printf("round trip (request -> host processes -> reply wakes engine), %zu blocks\n",
                options.blocks);
    std::printf("  p50 %.1f us, p99 %.1f us, p99.9 %.1f us, max %.1f us, timeouts %zu\n",
                percentile(sorted, 0.5), percentile(sorted, 0.99), percentile(sorted, 0.999),
                percentile(sorted, 1.0), timeouts);
    std::printf("  over 1 ms: %td, over half a block (%.0f us): %td, over a block (%.0f us): %td\n",
                over(1000.0), period_us / 2, over(period_us / 2), period_us, over(period_us));

    // 2. 実時間の周期での取りこぼし（製品の方式）。
    const std::uint64_t late_before = processor.late_blocks();
    auto next = Clock::now();
    std::size_t failed_at = 0;
    for (std::size_t i = 0; i < options.blocks; ++i) {
        next += kBlockPeriod;
        if (processor.process(context) == audio_core::PluginProcessStatus::kFailed) {
            failed_at = i + 1;
            break;
        }
        // 周期の終わりの手前まで眠り、残りは回して待つ。眠りの粗さでホストに余分な時間を渡さないため。
        std::this_thread::sleep_until(next - std::chrono::microseconds(500));
        while (Clock::now() < next) {
        }
    }
    std::printf("pipelined at %.2f ms period (+%zu samples), %zu blocks: late %llu",
                period_us / 1000.0, plugin_host::kIsolationDelaySamples, options.blocks,
                static_cast<unsigned long long>(processor.late_blocks() - late_before));
    if (failed_at != 0) {
        std::printf(", FAILED at block %zu", failed_at);
    }
    std::printf("\n");
    return failed_at == 0 ? 0 : 2;
}

}  // namespace

int main(int argc, char** argv) {
    const auto options = parse(argc, argv);
    if (!options) {
        std::fprintf(stderr,
                     "usage: vocroz-plugin-ipc-latency [engine|host] [--name NAME] "
                     "[--blocks N] [--load-us U]\n");
        return 64;
    }
    std::atomic<bool> stop{false};
    switch (options->role) {
        case Options::Role::kEngine:
            return run_engine(*options, true);
        case Options::Role::kHost:
            return run_host(*options, stop);
        case Options::Role::kBoth:
            break;
    }
    // エンジンの側が共有オブジェクトを作るまで、ホストの側は開き直す。
    std::thread host([&] {
        while (run_host(*options, stop) != 0 && !stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    const int result = run_engine(*options, false);
    stop.store(true);
    host.join();
    return result;
}
