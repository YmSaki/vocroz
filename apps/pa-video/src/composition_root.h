// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコンポジションルート（Windows だけ。docs/adr/0046-video-architecture.md）。
// pa-engine から継承した共有メモリ（録画と外部出力の音声）と、pa-engine との制御のパイプを
// つなぎ、コントロールスレッドのループと合成スレッドを回す。キャプチャと合成の部品（video-io）を
// 映像のパイプライン（VideoPipeline）に、エンコーダーと録画のファイル（video-io）を録画
// （VideoRecorder）に、SRT
// の接続（video-io）を外部出力（VideoStreamer）に注入する。録画と外部出力は
// エンコーダーを共有する。
//
// スレッド（AGENTS.md 2.3）:
// - コントロールスレッド: run() を呼んだメインスレッド。heartbeat の送信、リングの読み取り、
//   番組の状態の反映、ソースの取り込みの開始と破棄、合成の部品の作り直し
// - 合成スレッド: Win32ComposeThread。出力のフレームの間隔ごとに合成する
// - エンコードスレッドと録画の書き出しスレッド: Win32RecorderThreads
// - 外部出力の送信スレッド: Win32StreamThread
// - パイプの受信スレッド: pa-engine からのメッセージ。最新の値を預けるだけ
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
