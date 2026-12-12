// SPDX-License-Identifier: AGPL-3.0-only
//
// isolated_plugin_loader.h の実装と、make_isolated_plugin_loader()（factories.h）。

#include "isolated_plugin_loader.h"

#include <array>
#include <string>
#include <utility>
#include <variant>

#include "vocroz/plugin_host/isolated_block_channel.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include "isolated_host_client.h"
#include "isolated_plugin_instance.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;

// 名前に含める乱数のバイト数。同じログオンのセッションのほかのプロセスが名前を当てて、先に
// 作って横取りしたり、開いて覗いたりできない長さにする（128 ビット）。
constexpr std::size_t kNameRandomBytes = 16;

std::string random_hex(session::SecureRandom& random) {
    std::array<std::uint8_t, kNameRandomBytes> bytes{};
    random.fill(bytes);
    constexpr std::array<char, 16> kDigits{'0', '1', '2', '3', '4', '5', '6', '7',
                                           '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string text;
    for (const std::uint8_t byte : bytes) {
        text.push_back(kDigits[byte >> 4U]);
        text.push_back(kDigits[byte & 0x0FU]);
    }
    return text;
}

}  // namespace

IsolatedPluginLoader::IsolatedPluginLoader(std::unique_ptr<HostLauncher> launcher,
                                           session::SecureRandom& random,
                                           IsolatedLoaderTimeouts timeouts)
    : launcher_(std::move(launcher)), random_(random), timeouts_(timeouts) {}

common::Result<std::unique_ptr<session::PluginInstance>, session::PluginLoadError>
IsolatedPluginLoader::load(const session::PluginDescription& description) {
    constexpr auto kFailed = session::PluginLoadError::kInstantiateFailed;
    // Windows では共有メモリと合図が同じ名前空間に入るので、末尾で分ける。
    const std::string base = "plg-" + random_hex(random_);
    const std::string memory_name = base + "-m";
    const std::string signal_name = base + "-s";
    auto memory = make_shared_block_memory(memory_name, IsolatedBlockChannel::required_bytes(),
                                           SharedObjectMode::kCreate);
    auto signal = make_block_signal(signal_name, SharedObjectMode::kCreate);
    if (!memory || !signal || !IsolatedBlockChannel::create(memory.value()->bytes())) {
        return make_unexpected(kFailed);
    }
    auto process = launcher_->launch();
    if (!process) {
        return make_unexpected(kFailed);
    }
    auto client = std::make_unique<IsolatedHostClient>(std::move(process).value());
    auto reply =
        client->request(HostLoadRequest{description, memory_name, signal_name}, timeouts_.load);
    if (!reply) {
        // 読み込みの途中で落ちたか、止まった。どちらかをオペレーターに知らせられるよう区別する
        // （docs/adr/0063-plugin-out-of-process.md）。止まったホストは残さない。
        const auto error = client->is_lost() ? session::PluginLoadError::kHostLost
                                             : session::PluginLoadError::kNotResponding;
        client->shutdown(std::chrono::milliseconds{0});
        return make_unexpected(error);
    }
    if (const auto* failed = std::get_if<HostLoadFailedReply>(&*reply)) {
        client->shutdown(timeouts_.shutdown);
        return make_unexpected(failed->error);
    }
    const auto* loaded = std::get_if<HostLoadedReply>(&*reply);
    if (loaded == nullptr) {
        client->shutdown(std::chrono::milliseconds{0});
        return make_unexpected(kFailed);
    }
    auto processor = IsolatedPluginProcessor::create(
        std::move(memory).value(), std::move(signal).value(),
        IsolatedPluginProcessor::Config{loaded->layout, loaded->latency_samples});
    if (!processor) {
        client->shutdown(std::chrono::milliseconds{0});
        return make_unexpected(kFailed);
    }
    return std::unique_ptr<session::PluginInstance>(std::make_unique<IsolatedPluginInstance>(
        std::move(client), std::move(processor).value(),
        IsolatedRequestTimeouts{timeouts_.request, timeouts_.shutdown}));
}

std::unique_ptr<session::PluginLoader> make_isolated_plugin_loader(
    std::unique_ptr<HostLauncher> launcher, session::SecureRandom& random,
    IsolatedLoaderTimeouts timeouts) {
    return std::make_unique<IsolatedPluginLoader>(std::move(launcher), random, timeouts);
}

}  // namespace vocroz::plugin_host
