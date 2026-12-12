// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video からのメッセージの受け口。名前付きパイプの受信スレッドから、コントロールスレッドへ
// 移して VideoProcessSupervisor に渡す（docs/adr/0046-video-architecture.md）。
// デコード（信頼境界の検証）はコントロールスレッドの VideoProcessSupervisor が行う。
// メッセージは heartbeat を中心に 1 秒に数件で、受信スレッドで先に検証して減らす必要がないため。
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_listener.h"

#include "control_loop.h"

namespace vocroz::engine {

/// pa-video からのメッセージの受け口。
/// スレッド安全性: on_message() と on_closed() はパイプの受信スレッドから呼ばれる。
/// handler はコントロールスレッドで呼ぶ。
class VideoLinkReceiver final : public control_protocol::MessageListener {
public:
    /// メッセージを受け取る処理。コントロールスレッドで呼ぶ。
    using Handler = std::function<void(std::string_view message)>;

    /// @param loop    コントロールスレッドのループ。このオブジェクトより長く生存させる
    /// @param handler メッセージ（未検証の JSON）を受け取る処理
    /// @param logger  経路の異常の記録先。このオブジェクトより長く生存させる
    VideoLinkReceiver(ControlLoop& loop, Handler handler, common::Logger& logger)
        : loop_(loop), handler_(std::move(handler)), logger_(logger) {}

    /// メッセージをコントロールスレッドへ移して handler に渡す。
    void on_message(std::string_view message) override {
        loop_.post([this, text = std::string{message}] { handler_(text); });
    }

    /// 待ち受けを続けられなくなった。pa-video はつながれなくなり、heartbeat が途切れて
    /// 再起動の上限で FAILED になる。音声の処理は続ける。
    void on_closed() override {
        logger_.log(common::LogLevel::kError, "映像のプロセスとのパイプの待ち受けを続けられません");
    }

private:
    ControlLoop& loop_;
    Handler handler_;
    common::Logger& logger_;
};

}  // namespace vocroz::engine
