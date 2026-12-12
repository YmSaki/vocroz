// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプレビューの購読（set_video_preview）を、映像の窓（Production Editor）が開いている間だけに
// 保つ MessageChannel（docs/adr/0046-video-architecture.md）。
// エンジンの経路を包み、エンジンから UI へのメッセージをのぞいて映像の全体（"video"）の revision を
// 覚える。窓が閉じたら、remote-pa から購読をやめるコマンドを送る。
//
// 購読をやめるのを窓のページに任せないのは、閉じるボタン（ネイティブの枠）で閉じたときやページが
// ハングしたときに、ページがコマンドを送る機会がないため。エンジンは UI
// の再接続でも購読を外さないので、 外し損ねると、見る窓がないままプレビューの作成と転送が続く。
// 同じ理由で、つながった直後（前の remote-pa が購読したまま終わったかもしれない）に映像の窓が
// 開いていなければ、最初に映像の全体が届いたところで 1 回だけ購読をやめるコマンドを送る。
//
// 送るコマンドの応答（ack、reject）はすべての窓に届くが、どの窓の接頭辞とも違う request_id なので、
// どの窓も無視する（docs/adr/0038-routing-window.md）。
// 状態の正本はエンジンにあり、ここは届いた revision を読むだけで、状態を導き出さない。
// メッセージの中身は変えずにそのまま渡す。
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"

namespace vocroz::pa_desktop {

/// エンジン側の経路を包み、映像のプレビューの購読を映像の窓の開閉に合わせる MessageChannel。
/// スレッド安全性: send() と set_listener() は包んだ経路と同じ。set_wanted() はどのスレッドからも
/// 呼び出し可能（親機モードではメッセージスレッドから呼ぶ）。
class PreviewSubscriptionGuard final : public control_protocol::MessageChannel {
public:
    /// @param inner             包むエンジン側の経路。このオブジェクトより長く生存させる
    /// @param request_id_prefix 送るコマンドの request_id の接頭辞。どの窓の接頭辞とも違い、
    ///                          remote-pa の起動ごとに違う値にする（エンジンは request_id を覚えて
    ///                          重複を捨てるため。docs/adr/0044-ui-instance-namespace.md）
    /// @param wanted            作った時点で映像の窓が開いているか
    PreviewSubscriptionGuard(control_protocol::MessageChannel& inner, std::string request_id_prefix,
                             bool wanted);
    ~PreviewSubscriptionGuard() override;

    PreviewSubscriptionGuard(const PreviewSubscriptionGuard&) = delete;
    PreviewSubscriptionGuard& operator=(const PreviewSubscriptionGuard&) = delete;

    [[nodiscard]] common::Result<void, control_protocol::ChannelError> send(
        std::string_view message) override;
    void set_listener(control_protocol::MessageListener* listener) override;

    /// 映像の窓が開いているかを伝える。開いていた窓が閉じたら（true から false）、購読をやめる
    /// コマンドを送る。購読するのは窓のページで、ここからは購読しない。
    /// 映像の全体の revision がまだ届いていなければ送らず、届いたときに送る。
    /// @param wanted 映像の窓が開いているか
    void set_wanted(bool wanted);

private:
    /// 包んだ経路の受信を受け、revision を読んでから外のリスナーへ渡す。
    class Observer final : public control_protocol::MessageListener {
    public:
        explicit Observer(PreviewSubscriptionGuard& owner) noexcept : owner_(owner) {}
        void on_message(std::string_view message) override;
        void on_closed() override;

    private:
        PreviewSubscriptionGuard& owner_;
    };

    void observe(std::string_view message) noexcept;
    /// 窓が閉じていて、やめるコマンドがまだ送られていなければ、今の revision で送る。
    void release_if_unwanted() noexcept;

    control_protocol::MessageChannel& inner_;
    Observer observer_;
    control_protocol::MessageListener* listener_ = nullptr;
    const std::string request_id_prefix_;
    std::atomic<std::uint64_t> next_request_{1};
    std::atomic<bool> wanted_;
    /// 窓が閉じた後（か、つながった直後）に、まだ購読をやめるコマンドを送っていない。
    std::atomic<bool> release_pending_;
    std::atomic<bool> revision_known_{false};
    std::atomic<control_protocol::Revision> revision_{0};
};

}  // namespace vocroz::pa_desktop
