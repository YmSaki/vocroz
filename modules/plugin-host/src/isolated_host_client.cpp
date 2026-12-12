// SPDX-License-Identifier: AGPL-3.0-only
//
// isolated_host_client.h の実装。

#include "isolated_host_client.h"

#include <utility>
#include <variant>

#include "vocroz/plugin_host/constants.h"

namespace vocroz::plugin_host {

IsolatedHostClient::IsolatedHostClient(std::unique_ptr<HostProcess> process)
    : process_(std::move(process)), reader_([this] { read_loop(); }) {}

IsolatedHostClient::~IsolatedHostClient() {
    shutdown(std::chrono::milliseconds{0});
}

void IsolatedHostClient::read_loop() {
    for (;;) {
        const auto line = process_->read_line(kMaxHostMessageBytes);
        if (!line) {
            break;
        }
        auto reply = parse_host_reply(*line);
        // 読めない行は捨てる。ホストは標準出力をつなぎ替えているが、それより前にプラグインの
        // ライブラリが書いた文字が混じることがあり、それで経路ごと切るほどの誤りではないため。
        if (!reply) {
            continue;
        }
        if (std::holds_alternative<HostEditorClosedNotice>(reply.value().body)) {
            editor_closed_count_.fetch_add(1);
            editor_open_.store(false);
            continue;
        }
        const std::lock_guard lock(mutex_);
        // 時間切れで諦めた依頼の返事が遅れて届いたら捨てる。
        if (waiting_id_ != 0 && reply.value().id == waiting_id_) {
            reply_ = std::move(reply).value().body;
            replied_.notify_all();
        }
    }
    std::function<void()> handler;
    {
        const std::lock_guard lock(mutex_);
        lost_ = true;
        lost_flag_.store(true);
        editor_open_.store(false);
        handler = std::move(lost_handler_);
        replied_.notify_all();
    }
    if (handler) {
        handler();
    }
}

std::optional<HostReplyBody> IsolatedHostClient::request(HostRequestBody body,
                                                         std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    if (lost_ || shut_down_) {
        return std::nullopt;
    }
    const std::uint64_t id = ++next_id_;
    waiting_id_ = id;
    reply_.reset();
    lock.unlock();
    // 状態は数 MB になりうるので、書き込みは鍵を持たずに行う（読み出しのスレッドを止めない）。
    const bool written =
        process_->write_line(serialize_host_request(HostRequest{id, std::move(body)}));
    lock.lock();
    if (written) {
        replied_.wait_for(lock, timeout, [this] { return reply_.has_value() || lost_; });
    }
    waiting_id_ = 0;
    return std::exchange(reply_, std::nullopt);
}

void IsolatedHostClient::set_lost_handler(std::function<void()> handler) {
    std::unique_lock lock(mutex_);
    if (!lost_) {
        lost_handler_ = std::move(handler);
        return;
    }
    lock.unlock();
    handler();
}

bool IsolatedHostClient::is_lost() const noexcept {
    return lost_flag_.load();
}

std::uint64_t IsolatedHostClient::editor_closed_count() const noexcept {
    return editor_closed_count_.load();
}

void IsolatedHostClient::mark_editor_opened(std::uint64_t closed_count_before) noexcept {
    editor_open_.store(true);
    // 読み出しのスレッドが、その間に閉じた知らせかホストの終了を処理していたら、閉じたままにする。
    if (editor_closed_count_.load() != closed_count_before || lost_flag_.load()) {
        editor_open_.store(false);
    }
}

void IsolatedHostClient::mark_editor_closed() noexcept {
    editor_open_.store(false);
}

bool IsolatedHostClient::is_editor_open() const noexcept {
    return editor_open_.load();
}

void IsolatedHostClient::shutdown(std::chrono::milliseconds grace) {
    {
        const std::lock_guard lock(mutex_);
        if (shut_down_) {
            return;
        }
        shut_down_ = true;
        // 終わらせるのはこちらの都合なので、喪失として知らせない。
        lost_handler_ = nullptr;
    }
    process_->close_input();
    if (!process_->wait_for_exit(grace)) {
        process_->terminate();
    }
    if (reader_.joinable()) {
        reader_.join();
    }
}

}  // namespace vocroz::plugin_host
