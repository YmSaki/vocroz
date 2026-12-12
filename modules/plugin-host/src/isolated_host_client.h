// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine の側で、ホストのプロセス 1
// つと制御メッセージをやり取りする（docs/adr/0063-plugin-out-of-process.md）。
// ホストの標準出力は専用のスレッドで読み続け、依頼への返事を待っている呼び出し側に渡す。
// 出力が終わったら（ホストが落ちた、強制終了された）、喪失の知らせを呼んで処理を失敗にさせる。
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "vocroz/plugin_host/host_messages.h"
#include "vocroz/plugin_host/ports/host_process.h"

namespace vocroz::plugin_host {

/// ホスト 1 つとの制御の経路。
/// スレッド安全性: request()、set_lost_handler()、set_editor_open()、shutdown() は同じ 1 本の
/// スレッド（JUCE のメッセージスレッド）から呼ぶ。is_lost() と is_editor_open()
/// はどのスレッドからも 呼び出し可能。
class IsolatedHostClient {
public:
    /// 読み出しのスレッドを始める。
    /// @param process 起動したホスト
    explicit IsolatedHostClient(std::unique_ptr<HostProcess> process);
    /// shutdown() を呼ぶ。
    ~IsolatedHostClient();
    IsolatedHostClient(const IsolatedHostClient&) = delete;
    IsolatedHostClient& operator=(const IsolatedHostClient&) = delete;

    /// 依頼を送り、返事を待つ。
    /// @param body    依頼
    /// @param timeout 返事を待つ上限
    /// @return 返事。時間切れか、ホストが終わったら std::nullopt
    [[nodiscard]] std::optional<HostReplyBody> request(HostRequestBody body,
                                                       std::chrono::milliseconds timeout);

    /// ホストが終わったときに 1 回だけ呼ぶ処理を決める。すでに終わっていれば、その場で呼ぶ。
    /// @param handler 読み出しのスレッドから呼ばれる。待たずに戻ること
    void set_lost_handler(std::function<void()> handler);

    /// @return ホストの出力が終わっていれば true
    [[nodiscard]] bool is_lost() const noexcept;

    /// @return オペレーターがホストの中でエディターを閉じた知らせを受け取った回数
    [[nodiscard]] std::uint64_t editor_closed_count() const noexcept;

    /// エディターを開いたことを記録する。開く依頼を送った後に閉じた知らせが届いていれば
    /// （返事と知らせの順に読み出しのスレッドが先に処理した）、開いたことにしない。
    /// @param closed_count_before 開く依頼を送る前の editor_closed_count()
    void mark_editor_opened(std::uint64_t closed_count_before) noexcept;

    /// エディターを閉じたことを記録する。
    void mark_editor_closed() noexcept;

    /// @return エディターのウィンドウが開いていれば true
    [[nodiscard]] bool is_editor_open() const noexcept;

    /// ホストの標準入力を閉じて終わるよう知らせ、grace まで待って、終わらなければ強制終了する。
    /// 読み出しのスレッドも終える。2 回目以降は何もしない。
    /// @param grace 自分で終わるのを待つ上限
    void shutdown(std::chrono::milliseconds grace);

private:
    void read_loop();

    std::unique_ptr<HostProcess> process_;
    mutable std::mutex mutex_;
    std::condition_variable replied_;
    std::uint64_t next_id_ = 0;
    std::uint64_t waiting_id_ = 0;
    std::optional<HostReplyBody> reply_;
    std::function<void()> lost_handler_;
    bool lost_ = false;
    bool shut_down_ = false;
    std::atomic<bool> lost_flag_{false};
    std::atomic<bool> editor_open_{false};
    std::atomic<std::uint64_t> editor_closed_count_{0};
    std::thread reader_;  // 他のメンバーを使うので最後に宣言して最後に構築する
};

}  // namespace vocroz::plugin_host
