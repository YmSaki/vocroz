// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の起動オプションの定義とパース。pa-video は pa-engine が起動する内部プロセスで、
// 引数は pa-engine だけが渡す（docs/adr/0046-video-architecture.md）。
//   --version              : バージョンを表示して終了
//   --data-dir=<パス>      : pa-engine のデータフォルダ。パイプの名前とログの置き場所を決める
//   --log-level=<段階>     : error、warn、info、debug
//   --audio-feed=<ハンドル> : 録画と外部出力の音声の共有メモリの、継承したハンドルの値（10 進数）
#pragma once

#include <cstdint>
#include <string>
#include <variant>

#include "vocroz/common/cli.h"
#include "vocroz/common/ports/logger.h"

namespace vocroz::pa_video {

/// 実行するコマンド。
enum class Command {
    kRun,      ///< 映像のプロセスとして動く
    kVersion,  ///< バージョンを表示して終了する
};

/// 検証済みの起動オプション。
struct LaunchOptions {
    Command command = Command::kRun;
    /// pa-engine のデータフォルダ（UTF-8、空でない）。kRun のときだけ使う。
    std::string data_dir;
    /// これより低い重要度のログを出さない。既定は info。
    common::LogLevel log_level = common::LogLevel::kInfo;
    /// 共有メモリのハンドルの値（0 でない）。kRun のときだけ使う。
    std::uintptr_t audio_feed_handle = 0;
};

/// 引数の誤り。
struct LaunchError {
    /// 開発者向けの説明（pa-video は利用者が直接起動しないため）。
    std::string message;
};

/// 引数をパースする。未知の引数、同じ引数の重複、kRun での --data-dir と --audio-feed の欠けは
/// エラーにする。黙って既定値で動くと、pa-engine と別のデータフォルダのパイプを待ったり、
/// 共有メモリにつながずに動いたりして、原因の分かりにくい失敗になるため。
/// @param args プログラム名を除いた引数
/// @return 検証済みのオプションか、誤りの説明
/// スレッド安全性: 純粋関数。どのスレッドからも呼び出し可能。
[[nodiscard]] std::variant<LaunchOptions, LaunchError> parse_launch_options(common::Args args);

}  // namespace vocroz::pa_video
