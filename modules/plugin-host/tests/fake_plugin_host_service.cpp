// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の pa-plugin-host の代わり。本物と同じ IsolatedHostService に、フェイクのローダーと
// エディターのホストを注入し、標準入力の依頼の行を処理する。標準入力が閉じたら終わる。
// アウトオブプロセスのローダー（IsolatedPluginLoader）を、本物のプロセスをまたいで試すために使う。
//
// 読み込むプラグインの識別子で振る舞いを決める。
//   gain              : 0.5 倍のゲインを掛ける（遅延 32 サンプル）
//   missing           : 読み込みを kNotFound で失敗させる
//   crash-on-load     : 読み込みの途中で異常終了する
//   hang-on-load      : 読み込みの途中で止まる
//   crash-after-blocks: 20 ブロック処理したら異常終了する
//   hang-after-blocks : 20 ブロック処理したら処理の中で止まる
// エディターのタイトルが "autoclose" なら、開いた後にオペレーターが閉じたことにする。
// 「異常終了」は std::_Exit() で返事をせずに終わることで装う。

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "vocroz/plugin_host/isolated_host_service.h"

#include "fakes/fake_plugin_editor_host.h"
#include "fakes/fake_plugin_loader.h"
#include "fakes/fake_plugin_processor.h"

namespace {

using namespace vocroz;

constexpr float kGain = 0.5F;
constexpr std::size_t kLatency = 32;
constexpr std::size_t kBlocksBeforeFault = 20;
constexpr std::chrono::milliseconds kPollInterval{10};
// 異常終了を装う終了コード。std::abort() は Windows でダイアログを出すことがあるので使わない。
constexpr int kCrashExitCode = 134;

// 決めたブロック数の後に落ちるか止まる処理。
class FaultyProcessor final : public audio_core::PluginProcessor {
public:
    explicit FaultyProcessor(bool crash) : crash_(crash), inner_({2, 2}, kLatency, kGain) {}
    [[nodiscard]] audio_core::PluginBusLayout layout() const noexcept override {
        return inner_.layout();
    }
    [[nodiscard]] std::size_t latency_samples() const noexcept override {
        return inner_.latency_samples();
    }
    [[nodiscard]] audio_core::PluginProcessStatus process(
        const audio_core::PluginProcessContext& context) noexcept override {
        if (++count_ > kBlocksBeforeFault) {
            if (crash_) {
                std::_Exit(kCrashExitCode);
            }
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
        return inner_.process(context);
    }

private:
    bool crash_;
    audio_core::FakePluginProcessor inner_;
    std::size_t count_ = 0;
};

class BehaviorLoader final : public session::PluginLoader {
public:
    [[nodiscard]] common::Result<std::unique_ptr<session::PluginInstance>, session::PluginLoadError>
    load(const session::PluginDescription& description) override {
        const std::string& id = description.identifier;
        if (id == "missing") {
            return common::make_unexpected(session::PluginLoadError::kNotFound);
        }
        if (id == "crash-on-load") {
            std::_Exit(kCrashExitCode);
        }
        if (id == "hang-on-load") {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
        std::shared_ptr<audio_core::PluginProcessor> processor;
        if (id == "crash-after-blocks" || id == "hang-after-blocks") {
            processor = std::make_shared<FaultyProcessor>(id == "crash-after-blocks");
        } else {
            processor = std::make_shared<audio_core::FakePluginProcessor>(
                audio_core::PluginBusLayout{2, 2}, kLatency, kGain);
        }
        return std::unique_ptr<session::PluginInstance>(
            std::make_unique<session::FakePluginInstance>(processor, alive_));
    }

private:
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

// 開いたタイトルを覚えるエディターのホスト。
class TitleEditorHost final : public session::PluginEditorHost {
public:
    [[nodiscard]] common::Result<void, session::PluginEditorError> open(
        session::PluginInstance& instance, std::string_view title) override {
        title_ = title;
        return inner_.open(instance, title);
    }
    void close(const session::PluginInstance& instance) override {
        inner_.close(instance);
    }
    [[nodiscard]] bool is_open(const session::PluginInstance& instance) const override {
        return inner_.is_open(instance);
    }
    void close_all() override {
        inner_.close_all();
    }
    [[nodiscard]] const std::string& title() const noexcept {
        return title_;
    }

private:
    session::FakePluginEditorHost inner_;
    std::string title_;
};

}  // namespace

// 標準入力の行を別のスレッドで読み、メインのスレッド（JUCE のメッセージスレッドの代わり）へ渡す。
class LineReader {
public:
    LineReader()
        : thread_([this] {
              std::string line;
              while (std::getline(std::cin, line)) {
                  const std::lock_guard lock(mutex_);
                  lines_.push_back(line);
              }
              const std::lock_guard lock(mutex_);
              ended_ = true;
          }) {}
    LineReader(const LineReader&) = delete;
    LineReader& operator=(const LineReader&) = delete;
    // drain() が false を返した後（標準入力が閉じた後）に破棄する。
    ~LineReader() {
        thread_.join();
    }
    // 届いた行を取り出す。標準入力が閉じて行も残っていなければ false。
    bool drain(std::deque<std::string>& out) {
        const std::lock_guard lock(mutex_);
        out.swap(lines_);
        return !ended_ || !out.empty();
    }

private:
    std::mutex mutex_;
    std::deque<std::string> lines_;
    bool ended_ = false;
    std::thread thread_;  // 他のメンバーを使うので最後に宣言して最後に構築する
};

int main() {
    BehaviorLoader loader;
    TitleEditorHost editors;
    plugin_host::IsolatedHostService service(
        {loader, editors, [](std::string_view line) { std::cout << line << '\n'
                                                                << std::flush; },
         nullptr});
    LineReader reader;
    std::deque<std::string> lines;
    while (reader.drain(lines)) {
        for (std::string& line : lines) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            service.handle_line(line);
        }
        lines.clear();
        if (editors.title() == "autoclose") {
            editors.close_all();
        }
        service.poll_editor();
        std::this_thread::sleep_for(kPollInterval);
    }
    service.stop();
    return 0;
}
