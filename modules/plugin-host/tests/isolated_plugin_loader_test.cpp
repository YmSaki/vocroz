// SPDX-License-Identifier: AGPL-3.0-only
//
// アウトオブプロセスのローダー（make_isolated_plugin_loader()）を、本物のプロセスをまたいで検証する。
// ホストの代わりに fake_plugin_host_service（本物と同じ IsolatedHostService にフェイクのローダーを
// 注入したもの）を、本物のランチャー（make_host_launcher()）で起動する。読み込み、処理と PDC、
// 状態とエディターの依頼、ホストが読み込み中と処理中に落ちる、止まる、を確かめる。

#include <chrono>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include "fakes/fake_plugin_editor_host.h"
#include "support/drive_processor.h"

namespace vocroz::plugin_host {
namespace {

using namespace std::chrono_literals;

// fake_plugin_host_service のプラグインと同じ値。
constexpr float kGain = 0.5F;
constexpr std::size_t kLatency = 32;

// 名前の乱数。並列に動くテストのプロセスと名前が重ならないよう、OS の乱数を使う。
class DeviceRandom final : public session::SecureRandom {
public:
    void fill(std::span<std::uint8_t> out) noexcept override {
        for (std::uint8_t& byte : out) {
            byte = static_cast<std::uint8_t>(device_());
        }
    }

private:
    std::random_device device_;
};

session::PluginDescription plugin(const std::string& identifier) {
    session::PluginDescription description;
    description.name = identifier;
    description.file_path = "/plugins/" + identifier + ".vst3";
    description.identifier = identifier;
    return description;
}

class IsolatedPluginLoaderTest : public ::testing::Test {
protected:
    explicit IsolatedPluginLoaderTest(IsolatedLoaderTimeouts timeouts = {5s, 2s, 1s})
        : loader_(make_isolated_plugin_loader(
              make_host_launcher(VOCROZ_FAKE_PLUGIN_HOST_SERVICE, {}), random_, timeouts)) {}

    DeviceRandom random_;
    std::unique_ptr<session::PluginLoader> loader_;
};

TEST_F(IsolatedPluginLoaderTest, LoadsInHostAndAddsOneBlockOfLatency) {
    auto instance = loader_->load(plugin("gain"));
    ASSERT_TRUE(instance.has_value());
    const auto processor = instance.value()->processor();
    EXPECT_EQ(processor->layout().input_channels, 2U);
    EXPECT_EQ(processor->layout().output_channels, 2U);
    EXPECT_EQ(processor->latency_samples(), kLatency + kIsolationDelaySamples);
    const DriveResult result = drive_processor(*processor, kGain, 500);
    EXPECT_TRUE(result.saw_expected);
    EXPECT_FALSE(result.failed);
}

TEST_F(IsolatedPluginLoaderTest, SavesAndRestoresStateThroughTheHost) {
    auto instance = loader_->load(plugin("gain"));
    ASSERT_TRUE(instance.has_value());
    const std::vector<std::uint8_t> state(100'000, 0xA5);
    ASSERT_TRUE(instance.value()->restore_state(state).has_value());
    auto saved = instance.value()->save_state();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(saved.value(), state);
}

TEST_F(IsolatedPluginLoaderTest, OpensEditorInHostAndSeesOperatorClose) {
    auto instance = loader_->load(plugin("gain"));
    ASSERT_TRUE(instance.has_value());
    auto editors = make_isolating_editor_host(std::make_unique<session::FakePluginEditorHost>());
    ASSERT_TRUE(editors->open(*instance.value(), "Gain").has_value());
    EXPECT_TRUE(editors->is_open(*instance.value()));
    editors->close(*instance.value());
    EXPECT_FALSE(editors->is_open(*instance.value()));

    // ホストの中でオペレーターが閉じたら、知らせで閉じたことになる。
    ASSERT_TRUE(editors->open(*instance.value(), "autoclose").has_value());
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (editors->is_open(*instance.value()) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    EXPECT_FALSE(editors->is_open(*instance.value()));
}

TEST_F(IsolatedPluginLoaderTest, ReportsLoaderErrorFromHost) {
    auto instance = loader_->load(plugin("missing"));
    ASSERT_FALSE(instance.has_value());
    EXPECT_EQ(instance.error(), session::PluginLoadError::kNotFound);
}

TEST_F(IsolatedPluginLoaderTest, FailsWhenHostCrashesWhileLoading) {
    auto instance = loader_->load(plugin("crash-on-load"));
    ASSERT_FALSE(instance.has_value());
    EXPECT_EQ(instance.error(), session::PluginLoadError::kInstantiateFailed);
}

TEST_F(IsolatedPluginLoaderTest, FailsWhenHostExecutableIsMissing) {
    auto loader =
        make_isolated_plugin_loader(make_host_launcher("/nonexistent/pa-plugin-host", {}), random_);
    auto instance = loader->load(plugin("gain"));
    ASSERT_FALSE(instance.has_value());
    EXPECT_EQ(instance.error(), session::PluginLoadError::kInstantiateFailed);
}

TEST_F(IsolatedPluginLoaderTest, SilencesAndFailsWhenHostCrashesWhileProcessing) {
    auto instance = loader_->load(plugin("crash-after-blocks"));
    ASSERT_TRUE(instance.has_value());
    auto processor =
        std::dynamic_pointer_cast<IsolatedPluginProcessor>(instance.value()->processor());
    ASSERT_NE(processor, nullptr);
    // 落ちる前には処理した音が出て、落ちたら次のブロックから失敗（グラフが無音にする）になる。
    const DriveResult result = drive_processor(*processor, kGain, 2000, true, true);
    EXPECT_TRUE(result.saw_expected);
    EXPECT_TRUE(result.failed);
    EXPECT_EQ(processor->fault(), IsolationFault::kHostLost);
    // 落ちたホストには状態を頼めない。
    EXPECT_FALSE(instance.value()->save_state().has_value());
}

TEST_F(IsolatedPluginLoaderTest, FailsByDeadlineWhenHostHangsWhileProcessing) {
    auto instance = loader_->load(plugin("hang-after-blocks"));
    ASSERT_TRUE(instance.has_value());
    auto processor =
        std::dynamic_pointer_cast<IsolatedPluginProcessor>(instance.value()->processor());
    ASSERT_NE(processor, nullptr);
    // 約 500 ms 続けて間に合わなければ失敗にする。ブロックの間隔は 2 ms なので、余裕を見て回す。
    const DriveResult result = drive_processor(*processor, kGain, 5000, true, true);
    EXPECT_TRUE(result.failed);
    EXPECT_EQ(processor->fault(), IsolationFault::kDeadlineMissed);
    // 止まったホストも、破棄で強制終了して後に残さない（テストが終わること自体で確かめる）。
}

class IsolatedPluginLoaderTimeoutTest : public IsolatedPluginLoaderTest {
protected:
    IsolatedPluginLoaderTimeoutTest() : IsolatedPluginLoaderTest({300ms, 300ms, 100ms}) {}
};

TEST_F(IsolatedPluginLoaderTimeoutTest, GivesUpOnHostThatHangsWhileLoading) {
    const auto start = std::chrono::steady_clock::now();
    auto instance = loader_->load(plugin("hang-on-load"));
    ASSERT_FALSE(instance.has_value());
    EXPECT_EQ(instance.error(), session::PluginLoadError::kInstantiateFailed);
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
}

}  // namespace
}  // namespace vocroz::plugin_host
