// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコンポジションルート（Windows だけ。docs/adr/0046-video-architecture.md）。
// pa-engine から継承した共有メモリ（録画と外部出力の音声）と、pa-engine との制御のパイプを
// つなぎ、コントロールスレッドのループを回す。キャプチャ、合成、エンコード、録画、外部出力の
// 部品（video-io）は、それぞれの WP（V4〜V8）でここに足す。
//
// スレッド（AGENTS.md 2.3）:
// - コントロールスレッド: run() を呼んだメインスレッド。heartbeat の送信とリングの読み取り
// - パイプの受信スレッド: pa-engine からのメッセージ。止まる知らせを立てるだけ
#pragma once

#include <memory>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/steady_clock.h"

#include "launch_options.h"

namespace vocroz::pa_video {

/// pa-video の組み立てと実行。
/// スレッド安全性: メインスレッドで作り、run() もメインスレッドから 1 回だけ呼ぶ。
class CompositionRoot {
public:
    /// @param options 検証済みの起動オプション（command は kRun）
    explicit CompositionRoot(const LaunchOptions& options);
    CompositionRoot(const CompositionRoot&) = delete;
    CompositionRoot& operator=(const CompositionRoot&) = delete;
    ~CompositionRoot();

    /// pa-engine につなぎ、shutdown を受けるかパイプが切れるまで動かす。
    /// @return 終了コード（video_constants.h）
    [[nodiscard]] int run();

private:
    LaunchOptions options_;
    common::SteadyClock clock_;
    std::unique_ptr<common::Logger> logger_;
};

}  // namespace vocroz::pa_video
