// SPDX-License-Identifier: AGPL-3.0-only
//
// composition_root.h の実装。
//
// スレッド:
// - メインのスレッド: JUCE
// のメッセージループ。依頼の処理（プラグインの読み込み、状態、エディター）と
//   プラグインの破棄はここで行う。VST3
//   のプラグインはメッセージスレッドで作り、破棄する決まりのため。
// - 読み出しのスレッド: パイプから依頼の行を読み、メッセージスレッドへ積む。パイプが閉じたら
//   （pa-engine が終わるよう知らせた、pa-engine が落ちた）、メッセージループを止める。
// - 処理のスレッド: IsolatedHostService が読み込みのときに始める。MMCSS の「Pro Audio」に登録し、
//   pa-engine のオーディオスレッドと同じ優先度で処理する。

#include "composition_root.h"

#include <memory>
#include <string>
#include <thread>
#include <utility>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_host_service.h"
#include "vocroz/win32_support/mmcss_registration.h"

#include "host_app_constants.h"
#include "win/stdio_message_pipe.h"

namespace vocroz::plugin_host_app {
namespace {

// オペレーターがエディターを閉じたかを、メッセージスレッドで定期的に確かめる。
class EditorPoller final : public juce::Timer {
public:
    explicit EditorPoller(plugin_host::IsolatedHostService& service) : service_(service) {}
    ~EditorPoller() override {
        stopTimer();
    }
    EditorPoller(const EditorPoller&) = delete;
    EditorPoller& operator=(const EditorPoller&) = delete;

    void timerCallback() override {
        service_.poll_editor();
    }

private:
    plugin_host::IsolatedHostService& service_;
};

}  // namespace

int CompositionRoot::run() {
    win::suppress_crash_dialogs();
    // プラグインを読み込む前に、標準入出力をプラグインから切り離す。
    auto pipe = win::StdioMessagePipe::take_standard_handles();
    if (!pipe) {
        return kExitNoChannel;
    }

    const juce::ScopedJuceInitialiser_GUI juce_scope;
    auto loader = plugin_host::make_vst3_plugin_loader();
    auto editors = plugin_host::make_juce_plugin_editor_host();
    {
        plugin_host::IsolatedHostService service(
            {*loader, *editors, [&pipe](std::string_view line) { pipe->write_line(line); },
             [](const std::function<void()>& body) {
                 // 登録できなくても処理は続ける（優先度が普通のスレッドとして動く）。
                 const win32_support::MmcssRegistration mmcss;
                 body();
             }});
        EditorPoller poller(service);
        poller.startTimer(static_cast<int>(kEditorPollInterval.count()));

        std::thread reader([&pipe, &service] {
            while (auto line = pipe->read_line(plugin_host::kMaxHostMessageBytes)) {
                juce::MessageManager::callAsync(
                    [&service, text = std::move(*line)] { service.handle_line(text); });
            }
            juce::MessageManager::callAsync(
                [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
        });
        juce::MessageManager::getInstance()->runDispatchLoop();
        // ループを止めるのは読み出しのスレッドが終わるときだけなので、すぐに合流できる。
        reader.join();
        poller.stopTimer();
        service.stop();
    }
    editors->close_all();
    editors.reset();
    loader.reset();
    return kExitOk;
}

}  // namespace vocroz::plugin_host_app
