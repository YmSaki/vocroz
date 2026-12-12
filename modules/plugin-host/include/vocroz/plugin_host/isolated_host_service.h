// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインのホスト（pa-plugin-host）の中身（docs/adr/0063-plugin-out-of-process.md）。
// pa-engine からの依頼の行を受け取り、プラグインの読み込み、状態の保存と復元、エディターの開閉を
// 行って返事の行を書く。読み込んだら、共有メモリの受け渡し口に届くブロックを処理するスレッドを
// 始める。
//
// JUCE を使わないので、ローダーとエディターのホストをフェイクに差し替えて Linux の CI で試せる。
// pa-plugin-host は JUCE のローダーとエディターのホストを注入し、行の読み書きと JUCE の
// メッセージループだけを持つ。
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string_view>
#include <thread>

#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/plugin_host/host_messages.h"
#include "vocroz/plugin_host/ports/block_signal.h"
#include "vocroz/plugin_host/ports/shared_block_memory.h"
#include "vocroz/session/ports/plugin_editor_host.h"
#include "vocroz/session/ports/plugin_loader.h"

namespace vocroz::plugin_host {

/// ホストの中身。プラグインを 1 つだけ読み込む。
/// スレッド安全性: すべて JUCE のメッセージスレッド（プラグインを作り、破棄するスレッド）から呼ぶ。
class IsolatedHostService {
public:
    /// 処理のスレッドで本体を実行する関数。本体の前後にスレッドの設定（MMCSS への登録など）を
    /// 挟むために使う。受け取った本体を 1 回だけ呼んで戻ること。
    using ThreadRunner = std::function<void(const std::function<void()>& body)>;

    /// 注入する依存。どれもこのオブジェクトより長く生存させる（AGENTS.md 4.3）。
    struct Ports {
        session::PluginLoader& loader;       ///< プラグインの読み込み
        session::PluginEditorHost& editors;  ///< エディターのウィンドウ
        /// 返事と知らせの行を pa-engine へ書く（改行を含まない 1 行）。
        std::function<void(std::string_view line)> write_line;
        /// 処理のスレッドの本体を実行する。空なら本体をそのまま呼ぶ。
        ThreadRunner run_processing_thread;
    };

    explicit IsolatedHostService(Ports ports);
    /// stop() を呼ぶ。
    ~IsolatedHostService();
    IsolatedHostService(const IsolatedHostService&) = delete;
    IsolatedHostService& operator=(const IsolatedHostService&) = delete;

    /// pa-engine からの依頼の行を処理し、返事の行を書く。読めない行は捨てる（返事を書く番号が
    /// わからないため。pa-engine は時間切れで気付く）。
    /// @param line 標準入力から読んだ 1 行（改行を含まない）
    void handle_line(std::string_view line);

    /// オペレーターがエディターのウィンドウを閉じていたら、その知らせを書く。定期的に呼ぶ。
    void poll_editor();

    /// 処理のスレッドを止め、エディターを閉じ、プラグインを破棄する。2 回目以降は何もしない。
    void stop();

    /// @return プラグインを読み込んで、処理のスレッドが動いていれば true
    [[nodiscard]] bool is_serving() const noexcept;

private:
    [[nodiscard]] HostReplyBody load(const HostLoadRequest& request);
    [[nodiscard]] HostReplyBody save_state();
    [[nodiscard]] HostReplyBody restore_state(const HostRestoreStateRequest& request);
    [[nodiscard]] HostReplyBody open_editor(const HostOpenEditorRequest& request);
    [[nodiscard]] HostReplyBody close_editor();

    Ports ports_;
    std::unique_ptr<session::PluginInstance> instance_;
    std::shared_ptr<audio_core::PluginProcessor> processor_;
    std::unique_ptr<SharedBlockMemory> memory_;
    std::unique_ptr<BlockSignal> signal_;
    bool editor_open_ = false;
    std::atomic<bool> stop_processing_{false};
    std::thread processing_;
};

}  // namespace vocroz::plugin_host
