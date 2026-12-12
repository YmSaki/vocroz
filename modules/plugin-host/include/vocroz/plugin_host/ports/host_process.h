// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインのホスト（pa-plugin-host）のプロセスを起動し、標準入力と標準出力のパイプで行を
// やり取りするポート（docs/adr/0063-plugin-out-of-process.md）。Windows は CreateProcess と
// ジョブオブジェクト、Linux の CI は posix_spawn で実装し、アウトオブプロセスのローダーを
// 本物のプロセスをまたいで試せるようにする。
#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "vocroz/common/result.h"

namespace vocroz::plugin_host {

/// 起動したホストのプロセス。破棄すると、まだ動いていれば強制終了する。
/// スレッド安全性: read_line() は読み出し用のスレッド 1 本から、それ以外は別の 1 本のスレッドから
/// 呼ぶ。読み出しと書き込みは別のパイプなので、並行して呼んでよい。
class HostProcess {
public:
    virtual ~HostProcess() = default;

    /// ホストの標準入力に 1 行書く。改行は付け足す。
    /// @param line 改行を含まない 1 行
    /// @return 書けたら true。ホストが終わっていてパイプが閉じていれば false
    [[nodiscard]] virtual bool write_line(std::string_view line) = 0;

    /// ホストの標準出力から 1 行読む。行が届くまでブロックする。
    /// @param max_bytes 1 行の長さの上限。超えた行は捨てて、ホストが壊れているとみなす
    /// @return 改行を除いた 1 行。ホストが終わって出力が閉じた、または上限を超えたら std::nullopt
    ///         （以降も std::nullopt を返す）
    [[nodiscard]] virtual std::optional<std::string> read_line(std::size_t max_bytes) = 0;

    /// ホストの標準入力を閉じて、終わるよう知らせる。待たない。
    virtual void close_input() = 0;

    /// 終わるのを待つ。
    /// @param timeout 待つ上限
    /// @return 終わっていれば true
    [[nodiscard]] virtual bool wait_for_exit(std::chrono::milliseconds timeout) = 0;

    /// 強制終了する。終わっていれば何もしない。読み出し中の read_line() は std::nullopt で戻る。
    virtual void terminate() = 0;
};

/// ホストを起動できない理由。
enum class HostLaunchError {
    kExecutableMissing,  ///< ホストの実行ファイルがない
    kSystemError,        ///< パイプ、プロセス、ジョブオブジェクトを作れない
};

/// ホストのプロセスの起動。
/// スレッド安全性: 起動を依頼するスレッド 1 本から呼ぶ。
class HostLauncher {
public:
    virtual ~HostLauncher() = default;

    /// ホストを起動する。起動の完了は待たない。
    /// @return 起動したプロセスか、起動できない理由
    [[nodiscard]] virtual common::Result<std::unique_ptr<HostProcess>, HostLaunchError>
    launch() = 0;
};

}  // namespace vocroz::plugin_host
