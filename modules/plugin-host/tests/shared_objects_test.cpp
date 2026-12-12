// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有メモリと合図の実装（Windows は Win32、それ以外は POSIX）の検証と、
// 別プロセスのホスト（fake_isolated_plugin_host）とつないだ受け渡しの検証。
// プロセスをまたぐ試験は、子プロセスの起動を POSIX で書いているので Windows では飛ばす。
// Windows の実プロセスでの確認は docs/testing/plugin-out-of-process.md の手順で行う。

#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include "support/unique_object_name.h"

#if !defined(_WIN32)
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace vocroz::plugin_host {
namespace {

using audio_core::PluginProcessContext;
using audio_core::PluginProcessStatus;

TEST(SharedObjectsTest, OpensCreatedMemoryAndSeesTheSameBytes) {
    const std::string name = unique_object_name("mem");
    auto created = make_shared_block_memory(name, 4096, SharedObjectMode::kCreate);
    ASSERT_TRUE(created.has_value());
    auto opened = make_shared_block_memory(name, 4096, SharedObjectMode::kOpen);
    ASSERT_TRUE(opened.has_value());
    created.value()->bytes()[100] = std::byte{42};
    EXPECT_EQ(opened.value()->bytes()[100], std::byte{42});
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(created.value()->bytes().data()) % 64, 0U);
}

TEST(SharedObjectsTest, RefusesToCreateAnExistingName) {
    const std::string name = unique_object_name("dup");
    auto first = make_shared_block_memory(name, 4096, SharedObjectMode::kCreate);
    ASSERT_TRUE(first.has_value());
    auto second = make_shared_block_memory(name, 4096, SharedObjectMode::kCreate);
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error(), SharedObjectError::kAlreadyExists);

    const std::string signal_name = unique_object_name("dupsig");
    auto signal = make_block_signal(signal_name, SharedObjectMode::kCreate);
    ASSERT_TRUE(signal.has_value());
    auto again = make_block_signal(signal_name, SharedObjectMode::kCreate);
    ASSERT_FALSE(again.has_value());
    EXPECT_EQ(again.error(), SharedObjectError::kAlreadyExists);
}

TEST(SharedObjectsTest, ReportsMissingAndInvalidNames) {
    const std::string name = unique_object_name("missing");
    auto memory = make_shared_block_memory(name, 4096, SharedObjectMode::kOpen);
    ASSERT_FALSE(memory.has_value());
    EXPECT_EQ(memory.error(), SharedObjectError::kNotFound);
    auto signal = make_block_signal(name, SharedObjectMode::kOpen);
    ASSERT_FALSE(signal.has_value());
    EXPECT_EQ(signal.error(), SharedObjectError::kNotFound);
    EXPECT_EQ(make_block_signal("bad/name", SharedObjectMode::kCreate).error(),
              SharedObjectError::kInvalidName);
}

TEST(SharedObjectsTest, NamesAreGoneAfterCreatorIsDestroyed) {
    const std::string name = unique_object_name("gone");
    {
        auto created = make_shared_block_memory(name, 4096, SharedObjectMode::kCreate);
        ASSERT_TRUE(created.has_value());
    }
    EXPECT_FALSE(make_shared_block_memory(name, 4096, SharedObjectMode::kOpen).has_value());
}

TEST(SharedObjectsTest, WakesWaiterOnNotifyAndTimesOutOtherwise) {
    const std::string name = unique_object_name("sig");
    auto created = make_block_signal(name, SharedObjectMode::kCreate);
    ASSERT_TRUE(created.has_value());
    auto opened = make_block_signal(name, SharedObjectMode::kOpen);
    ASSERT_TRUE(opened.has_value());
    EXPECT_FALSE(opened.value()->wait_for(std::chrono::milliseconds(1)));
    created.value()->notify();
    EXPECT_TRUE(opened.value()->wait_for(std::chrono::milliseconds(1000)));
}

#if !defined(_WIN32)

// fake_isolated_plugin_host を起動し、"ready"
// を読むまで待つ。標準入力をパイプにして、閉じると終わる。
class FakeHostProcess {
public:
    FakeHostProcess(const std::string& memory, const std::string& signal, const std::string& mode,
                    std::size_t blocks) {
        int in[2];
        int out[2];
        EXPECT_EQ(::pipe(in), 0);
        EXPECT_EQ(::pipe(out), 0);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, in[0], 0);
        posix_spawn_file_actions_adddup2(&actions, out[1], 1);
        posix_spawn_file_actions_addclose(&actions, in[1]);
        posix_spawn_file_actions_addclose(&actions, out[0]);
        std::string exe = VOCROZ_FAKE_ISOLATED_PLUGIN_HOST;
        std::string count = std::to_string(blocks);
        std::vector<char*> argv = {exe.data(),
                                   const_cast<char*>(memory.c_str()),
                                   const_cast<char*>(signal.c_str()),
                                   const_cast<char*>(mode.c_str()),
                                   count.data(),
                                   nullptr};
        EXPECT_EQ(::posix_spawn(&pid_, exe.c_str(), &actions, nullptr, argv.data(), environ), 0);
        posix_spawn_file_actions_destroy(&actions);
        ::close(in[0]);
        ::close(out[1]);
        stdin_ = in[1];
        char line[16] = {};
        std::size_t read = 0;
        while (read < 6) {
            const ssize_t n = ::read(out[0], line + read, sizeof(line) - 1 - read);
            if (n <= 0) {
                break;
            }
            read += static_cast<std::size_t>(n);
        }
        ::close(out[0]);
        ready_ = std::strncmp(line, "ready\n", 6) == 0;
    }

    ~FakeHostProcess() {
        if (stdin_ >= 0) {
            ::close(stdin_);
        }
        if (pid_ > 0 && !reaped_) {
            ::kill(pid_, SIGKILL);
            int status = 0;
            ::waitpid(pid_, &status, 0);
        }
    }

    FakeHostProcess(const FakeHostProcess&) = delete;
    FakeHostProcess& operator=(const FakeHostProcess&) = delete;

    [[nodiscard]] bool ready() const {
        return ready_;
    }

    // 子プロセスを強制終了し、終わるのを待つ（ホストのプロセスが落ちたことの再現）。
    void kill_and_wait() {
        ::kill(pid_, SIGKILL);
        int status = 0;
        ::waitpid(pid_, &status, 0);
        reaped_ = true;
    }

    // 子プロセスが終わっていれば true を返す（ホストを見張るスレッドの判定の代わり）。
    [[nodiscard]] bool exited() {
        if (reaped_) {
            return true;
        }
        int status = 0;
        reaped_ = ::waitpid(pid_, &status, WNOHANG) == pid_;
        return reaped_;
    }

private:
    pid_t pid_ = 0;
    int stdin_ = -1;
    bool ready_ = false;
    bool reaped_ = false;
};

// pa-engine 側を作り、別プロセスのホストにつなぐ。
struct EngineSide {
    std::string memory_name = unique_object_name("plg");
    std::string signal_name = unique_object_name("plgsig");
    std::shared_ptr<IsolatedPluginProcessor> processor;
    std::unique_ptr<FakeHostProcess> host;

    EngineSide(const std::string& mode, std::size_t blocks) {
        auto memory = make_shared_block_memory(memory_name, IsolatedBlockChannel::required_bytes(),
                                               SharedObjectMode::kCreate);
        auto signal = make_block_signal(signal_name, SharedObjectMode::kCreate);
        EXPECT_TRUE(memory.has_value() && signal.has_value());
        EXPECT_TRUE(IsolatedBlockChannel::create(memory.value()->bytes()).has_value());
        host = std::make_unique<FakeHostProcess>(memory_name, signal_name, mode, blocks);
        EXPECT_TRUE(host->ready());
        processor =
            IsolatedPluginProcessor::create(std::move(memory.value()), std::move(signal.value()),
                                            {audio_core::PluginBusLayout{2, 2}, 0})
                .value();
    }

    // 1 ブロックを処理し、オーディオの周期の代わりに待つ。
    PluginProcessStatus run(std::vector<float>& left, std::vector<float>& right,
                            std::chrono::microseconds period) {
        std::array<float*, 2> channels = {left.data(), right.data()};
        PluginProcessContext context;
        context.channels = channels;
        context.frames = left.size();
        const PluginProcessStatus status = processor->process(context);
        std::this_thread::sleep_for(period);
        return status;
    }
};

TEST(SharedObjectsTest, OtherProcessProcessesBlocksWithOneBlockDelay) {
    EngineSide engine("normal", 0);
    float next = 1.0F;
    std::vector<float> input;
    std::vector<float> output;
    std::size_t audible_blocks = 0;
    // CI の機械は混んでいて間に合わないブロックが出うるので、周期は実際（約 2.7 ms）より長く取る。
    for (int block = 0; block < 100; ++block) {
        std::vector<float> left(128);
        std::vector<float> right(128);
        for (std::size_t s = 0; s < 128; ++s) {
            left[s] = next;
            right[s] = next;
            input.push_back(next);
            next += 1.0F;
        }
        ASSERT_EQ(engine.run(left, right, std::chrono::milliseconds(5)), PluginProcessStatus::kOk);
        audible_blocks += left[0] != 0.0F ? 1 : 0;
        output.insert(output.end(), left.begin(), left.end());
    }
    // 音の出たサンプルは、どれも 1 ブロック前の入力にゲインを掛けたもの。間に合わなかった
    // ブロックの後も、遅れは 1 ブロックのまま変わらない。
    for (std::size_t t = 0; t < output.size(); ++t) {
        if (output[t] != 0.0F) {
            ASSERT_GE(t, kIsolationDelaySamples);
            ASSERT_EQ(output[t], 0.5F * input[t - kIsolationDelaySamples]) << "t=" << t;
        }
    }
    EXPECT_GE(audible_blocks, 50U);
}

TEST(SharedObjectsTest, FailsAsHostLostWhenHostProcessCrashes) {
    EngineSide engine("crash", 5);
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    PluginProcessStatus status = PluginProcessStatus::kOk;
    for (int block = 0; block < 1000 && status == PluginProcessStatus::kOk; ++block) {
        // pa-engine では、ホストを見張るスレッドがプロセスの終了を知らせる。
        if (engine.host->exited()) {
            engine.processor->mark_host_lost();
        }
        status = engine.run(left, right, std::chrono::milliseconds(3));
    }
    EXPECT_NE(status, PluginProcessStatus::kOk);
    EXPECT_NE(status, PluginProcessStatus::kFailed);
    // 見張りの知らせと、間に合わないことのどちらが先でも、失敗にする。
    EXPECT_NE(engine.processor->fault(), IsolationFault::kNone);
    EXPECT_NE(engine.processor->fault(), IsolationFault::kPluginFailed);
}

TEST(SharedObjectsTest, FailsAsDeadlineMissedWhenHostProcessHangs) {
    EngineSide engine("hang", 5);
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    PluginProcessStatus status = PluginProcessStatus::kOk;
    int blocks = 0;
    for (; blocks < 1000 && status == PluginProcessStatus::kOk; ++blocks) {
        status = engine.run(left, right, std::chrono::milliseconds(3));
    }
    EXPECT_EQ(status, PluginProcessStatus::kNotResponding);
    EXPECT_EQ(engine.processor->fault(), IsolationFault::kDeadlineMissed);
    EXPECT_FALSE(engine.host->exited());
}

TEST(SharedObjectsTest, FailsAsPluginFailedWhenPluginFailsInOtherProcess) {
    EngineSide engine("fail", 3);
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    PluginProcessStatus status = PluginProcessStatus::kOk;
    for (int block = 0; block < 1000 && status == PluginProcessStatus::kOk; ++block) {
        status = engine.run(left, right, std::chrono::milliseconds(5));
    }
    EXPECT_EQ(status, PluginProcessStatus::kFailed);
    EXPECT_EQ(engine.processor->fault(), IsolationFault::kPluginFailed);
}

TEST(SharedObjectsTest, HostProcessIsUnaffectedWhenEngineSideIsDestroyedFirst) {
    auto engine = std::make_unique<EngineSide>("normal", 0);
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    (void)engine->run(left, right, std::chrono::milliseconds(1));
    engine->processor.reset();
    // 共有メモリの名前が消えても、対応付け済みのホストは落ちない（標準入力を閉じると終わる）。
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(engine->host->exited());
}

#endif

}  // namespace
}  // namespace vocroz::plugin_host
