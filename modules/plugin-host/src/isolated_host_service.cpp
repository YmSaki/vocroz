// SPDX-License-Identifier: AGPL-3.0-only
//
// isolated_host_service.h の実装。

#include "vocroz/plugin_host/isolated_host_service.h"

#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_block_channel.h"
#include "vocroz/plugin_host/isolated_block_server.h"

namespace vocroz::plugin_host {

IsolatedHostService::IsolatedHostService(Ports ports) : ports_(std::move(ports)) {}

IsolatedHostService::~IsolatedHostService() {
    stop();
}

void IsolatedHostService::handle_line(std::string_view line) {
    auto request = parse_host_request(line);
    if (!request) {
        return;
    }
    const std::uint64_t id = request.value().id;
    HostReplyBody reply = std::visit(
        [this](const auto& body) -> HostReplyBody {
            using Body = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<Body, HostLoadRequest>) {
                return load(body);
            } else if constexpr (std::is_same_v<Body, HostSaveStateRequest>) {
                return save_state();
            } else if constexpr (std::is_same_v<Body, HostRestoreStateRequest>) {
                return restore_state(body);
            } else if constexpr (std::is_same_v<Body, HostOpenEditorRequest>) {
                return open_editor(body);
            } else {
                static_assert(std::is_same_v<Body, HostCloseEditorRequest>);
                return close_editor();
            }
        },
        request.value().body);
    ports_.write_line(serialize_host_reply(HostReply{id, std::move(reply)}));
}

HostReplyBody IsolatedHostService::load(const HostLoadRequest& request) {
    constexpr HostLoadFailedReply kFailed{session::PluginLoadError::kInstantiateFailed};
    // 1 つのホストには 1 つのプラグインだけを読み込む。落ちたときに巻き込むのをそのプラグインに
    // 限るため。
    if (instance_) {
        return kFailed;
    }
    auto memory = make_shared_block_memory(
        request.memory_name, IsolatedBlockChannel::required_bytes(), SharedObjectMode::kOpen);
    auto signal = make_block_signal(request.signal_name, SharedObjectMode::kOpen);
    if (!memory || !signal) {
        return kFailed;
    }
    auto channel = IsolatedBlockChannel::attach(memory.value()->bytes());
    if (!channel) {
        return kFailed;
    }
    auto instance = ports_.loader.load(request.description);
    if (!instance) {
        return HostLoadFailedReply{instance.error()};
    }
    instance_ = std::move(instance).value();
    processor_ = instance_->processor();
    memory_ = std::move(memory).value();
    signal_ = std::move(signal).value();
    const audio_core::PluginBusLayout layout = processor_->layout();
    const std::size_t latency = processor_->latency_samples();

    stop_processing_.store(false);
    processing_ = std::thread([this, channel = channel.value()] {
        IsolatedBlockServer server(channel, *processor_);
        const auto body = [this, &server] {
            server.run(*signal_, stop_processing_, kIsolatedServePollInterval);
        };
        if (ports_.run_processing_thread) {
            ports_.run_processing_thread(body);
        } else {
            body();
        }
    });
    return HostLoadedReply{layout, latency};
}

HostReplyBody IsolatedHostService::save_state() {
    if (!instance_) {
        return HostFailedReply{};
    }
    auto state = instance_->save_state();
    // 制御メッセージで運べない大きさの状態は、取れなかったことにする。
    if (!state || state.value().size() > kMaxHostStateBytes) {
        return HostFailedReply{};
    }
    return HostStateReply{std::move(state).value()};
}

HostReplyBody IsolatedHostService::restore_state(const HostRestoreStateRequest& request) {
    if (!instance_ || !instance_->restore_state(request.state)) {
        return HostFailedReply{};
    }
    return HostDoneReply{};
}

HostReplyBody IsolatedHostService::open_editor(const HostOpenEditorRequest& request) {
    if (!instance_ || !ports_.editors.open(*instance_, request.title)) {
        return HostFailedReply{};
    }
    editor_open_ = true;
    return HostDoneReply{};
}

HostReplyBody IsolatedHostService::close_editor() {
    if (instance_) {
        ports_.editors.close(*instance_);
    }
    editor_open_ = false;
    return HostDoneReply{};
}

void IsolatedHostService::poll_editor() {
    if (!editor_open_ || !instance_ || ports_.editors.is_open(*instance_)) {
        return;
    }
    editor_open_ = false;
    ports_.write_line(serialize_host_reply(HostReply{0, HostEditorClosedNotice{}}));
}

void IsolatedHostService::stop() {
    stop_processing_.store(true);
    if (processing_.joinable()) {
        // 合図を待っている処理のスレッドを、ポーリングの間隔を待たずに起こす。
        signal_->notify();
        processing_.join();
    }
    if (instance_) {
        ports_.editors.close(*instance_);
    }
    editor_open_ = false;
    processor_.reset();
    instance_.reset();
    signal_.reset();
    memory_.reset();
}

bool IsolatedHostService::is_serving() const noexcept {
    return processing_.joinable() && !stop_processing_.load();
}

}  // namespace vocroz::plugin_host
