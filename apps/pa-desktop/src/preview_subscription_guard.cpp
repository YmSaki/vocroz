// SPDX-License-Identifier: AGPL-3.0-only
//
// preview_subscription_guard.h の実装。

#include "preview_subscription_guard.h"

#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/json_codec.h"

namespace vocroz::pa_desktop {
namespace {

namespace cp = control_protocol;

// 映像の全体の entity。session の kVideoEntityId と同じ値（購読は映像の全体に対するコマンド）。
constexpr const char* kVideoEntityId = "video";

}  // namespace

PreviewSubscriptionGuard::PreviewSubscriptionGuard(cp::MessageChannel& inner,
                                                   std::string request_id_prefix, bool wanted)
    : inner_(inner),
      observer_(*this),
      request_id_prefix_(std::move(request_id_prefix)),
      wanted_(wanted),
      // つながった直後は、前の remote-pa が購読したまま終わったかもしれないので、窓が開いて
      // いなければ 1 回やめておく。
      release_pending_(!wanted) {}

PreviewSubscriptionGuard::~PreviewSubscriptionGuard() {
    inner_.set_listener(nullptr);
}

common::Result<void, cp::ChannelError> PreviewSubscriptionGuard::send(std::string_view message) {
    return inner_.send(message);
}

void PreviewSubscriptionGuard::set_listener(cp::MessageListener* listener) {
    // SessionActivityTap と同じく、先に受信を止めてから入れ替える。
    inner_.set_listener(nullptr);
    listener_ = listener;
    if (listener_ != nullptr) {
        inner_.set_listener(&observer_);
    }
}

void PreviewSubscriptionGuard::set_wanted(bool wanted) {
    const bool was = wanted_.exchange(wanted, std::memory_order_acq_rel);
    if (wanted) {
        // 開いた窓のページが購読する。ここで覚えていたやめる予定は取り消す。
        release_pending_.store(false, std::memory_order_release);
        return;
    }
    if (was) {
        release_pending_.store(true, std::memory_order_release);
    }
    release_if_unwanted();
}

void PreviewSubscriptionGuard::release_if_unwanted() noexcept {
    if (wanted_.load(std::memory_order_acquire) ||
        !revision_known_.load(std::memory_order_acquire)) {
        return;
    }
    // 送るのは 1 回だけ。メッセージスレッドとパイプの受信スレッドの両方から呼ばれうる。
    if (!release_pending_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    try {
        cp::DiscreteCommand command;
        command.request_id = request_id_prefix_ + "." +
                             std::to_string(next_request_.fetch_add(1, std::memory_order_relaxed));
        command.entity_id = kVideoEntityId;
        command.expected_revision = revision_.load(std::memory_order_acquire);
        command.body = cp::SetVideoPreview{false};
        // 送れないのはエンジンとの経路が閉じたときだけで、そのときは購読も意味を持たない。
        (void)inner_.send(cp::encode_ui_to_engine(command));
    } catch (...) {
        // 組み立ての失敗（メモリ不足）は中継に影響させない。購読が残るだけで、音声には影響しない。
    }
}

void PreviewSubscriptionGuard::observe(std::string_view message) noexcept {
    try {
        const auto decoded = cp::decode_engine_to_ui(message);
        if (!decoded) {
            return;
        }
        const auto* updated = std::get_if<cp::VideoUpdated>(&decoded.value());
        if (updated == nullptr) {
            return;
        }
        revision_.store(updated->video.revision, std::memory_order_release);
        revision_known_.store(true, std::memory_order_release);
    } catch (...) {
        // デコードの失敗は中継に影響させない（のぞくだけなので、覚えた値はそのまま残す）。
        return;
    }
    release_if_unwanted();
}

void PreviewSubscriptionGuard::Observer::on_message(std::string_view message) {
    // UI
    // へ渡す前に送るので、やめるコマンドは、この知らせを見た窓が送るコマンドより先にエンジンに届く。
    owner_.observe(message);
    if (owner_.listener_ != nullptr) {
        owner_.listener_->on_message(message);
    }
}

void PreviewSubscriptionGuard::Observer::on_closed() {
    if (owner_.listener_ != nullptr) {
        owner_.listener_->on_closed();
    }
}

}  // namespace vocroz::pa_desktop
