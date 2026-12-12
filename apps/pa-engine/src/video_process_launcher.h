// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）を起動するポートと、起動したプロセスの操作
// （docs/adr/0046-video-architecture.md）。本番は Win32VideoProcessLauncher（ジョブオブジェクト、
// 優先度、共有メモリのハンドルの継承）で実装し、テストはフェイクに差し替える。
#pragma once

#include <chrono>
#include <memory>

#include "vocroz/common/result.h"

namespace vocroz::engine {

/// 起動した映像のプロセス。破棄してもプロセスは止めない（止めるのは terminate()）。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class VideoProcess {
public:
    virtual ~VideoProcess() = default;

    /// プロセスが終わっていれば true を返す。待たない。
    [[nodiscard]] virtual bool has_exited() = 0;

    /// 終わるのを待つ。
    /// @param timeout 待つ上限
    /// @return 終わっていれば true
    [[nodiscard]] virtual bool wait_for_exit(std::chrono::milliseconds timeout) = 0;

    /// プロセスを強制的に終わらせる。終わっていれば何もしない。
    virtual void terminate() = 0;
};

/// 映像のプロセスを起動できない理由。
enum class VideoLaunchError {
    kExecutableMissing,  ///< pa-video の実行ファイルが見つからない
    kSystemError,        ///< プロセスかジョブオブジェクトを作れない
};

/// 映像のプロセスの起動。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class VideoProcessLauncher {
public:
    virtual ~VideoProcessLauncher() = default;

    /// pa-video を起動する。起動の完了（パイプへの接続）は待たない。
    /// @return 起動したプロセスか、起動できない理由
    [[nodiscard]] virtual common::Result<std::unique_ptr<VideoProcess>, VideoLaunchError>
    launch() = 0;
};

}  // namespace vocroz::engine
