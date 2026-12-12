// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の起動（VideoProcessLauncher の Win32 の実装。docs/adr/0046-video-architecture.md）。
// - pa-engine.exe と同じフォルダ（同じバージョンのフォルダ）の pa-video.exe を起動する
// - ジョブオブジェクト（JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE）に入れ、pa-engine が異常終了しても
//   pa-video が残らないようにする
// - 優先度クラスを BELOW_NORMAL にし、CPU が足りないときに pa-engine のオーディオスレッドと
//   子機との送受信のスレッドに譲る（pa-engine の優先度は変えない。ADR-0008）
// - 録画と外部出力の音声の共有メモリのハンドルだけを継承させ（PROC_THREAD_ATTRIBUTE_HANDLE_LIST）、
//   その値を --audio-feed で渡す
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "vocroz/common/ports/logger.h"

#include "video_process_launcher.h"

namespace vocroz::engine::win {

/// pa-video の起動。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class Win32VideoProcessLauncher final : public VideoProcessLauncher {
public:
    /// @param executable  pa-video.exe のパス
    /// @param data_dir    pa-engine の --data-dir（絶対パス）。パイプの名前とログの置き場所に使う
    /// @param log_level   pa-video に渡す --log-level の値
    /// @param feed_memory 共有メモリのハンドル（HANDLE）。このオブジェクトより長く生存させる
    /// @param logger      起動の失敗の記録先。このオブジェクトより長く生存させる
    Win32VideoProcessLauncher(std::filesystem::path executable,
                              const std::filesystem::path& data_dir, std::string_view log_level,
                              void* feed_memory, common::Logger& logger);
    Win32VideoProcessLauncher(const Win32VideoProcessLauncher&) = delete;
    Win32VideoProcessLauncher& operator=(const Win32VideoProcessLauncher&) = delete;
    /// ジョブオブジェクトを閉じる。中に残った pa-video は OS が終わらせる。
    ~Win32VideoProcessLauncher() override;

    [[nodiscard]] common::Result<std::unique_ptr<VideoProcess>, VideoLaunchError> launch() override;

private:
    // 起動のたびに作り直さず、同じジョブに入れ続ける。
    [[nodiscard]] bool ensure_job();

    std::filesystem::path executable_;
    std::wstring arguments_;  // 実行ファイルのパスと --audio-feed を除いた引数
    void* feed_memory_;
    common::Logger& logger_;
    // windows.h を公開しないよう HANDLE を void* で持つ。
    void* job_ = nullptr;
};

}  // namespace vocroz::engine::win
