// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine との制御メッセージのパイプ（ホストの標準入力と標準出力）を、プラグインから切り離して
// 持つ（docs/adr/0063-plugin-out-of-process.md）。
//
// プラグインのライブラリが printf などで標準出力に書くと、制御メッセージの行が壊れる。そのため
// プラグインを読み込む前に、標準入出力のハンドルを複製して自分だけで持ち、プロセスの標準入出力
// （Win32 の標準ハンドルと CRT の stdin、stdout）は捨て先（NUL）につなぎ替える。
#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace vocroz::plugin_host_app::win {

/// 制御メッセージのパイプ。
/// スレッド安全性: read_line() は読み出し用のスレッド 1 本から、write_line() は JUCE のメッセージ
/// スレッドから呼ぶ。
class StdioMessagePipe {
public:
    /// 標準入出力を取り上げて、パイプを作る。
    /// @return パイプ。標準入出力のハンドルがないか、複製できなければ null
    [[nodiscard]] static std::unique_ptr<StdioMessagePipe> take_standard_handles();

    /// @param input  pa-engine からの依頼を読むハンドル（所有する）
    /// @param output pa-engine へ返事を書くハンドル（所有する）
    StdioMessagePipe(void* input, void* output) noexcept;
    ~StdioMessagePipe();
    StdioMessagePipe(const StdioMessagePipe&) = delete;
    StdioMessagePipe& operator=(const StdioMessagePipe&) = delete;

    /// 1 行読む。行が届くまでブロックする。
    /// @param max_bytes 1 行の長さの上限
    /// @return 改行を除いた 1 行。pa-engine が入力を閉じた、または上限を超えたら std::nullopt
    [[nodiscard]] std::optional<std::string> read_line(std::size_t max_bytes);

    /// 1 行書く。改行は付け足す。pa-engine が終わっていれば何もしない。
    void write_line(std::string_view line);

private:
    void* input_;
    void* output_;
    std::string buffer_;
    bool ended_ = false;
};

/// 異常終了のときに Windows のエラーの画面を出さないようにする。出すと画面が閉じられるまで
/// プロセスが終わらず、pa-engine がパイプの終わりで気付くのが遅れるため。
void suppress_crash_dialogs() noexcept;

}  // namespace vocroz::plugin_host_app::win
