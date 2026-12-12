// SPDX-License-Identifier: AGPL-3.0-only
//
// プロセスをまたいで「処理するブロックが届いた」ことを知らせる合図のポート
// （docs/adr/0063-plugin-out-of-process.md）。
// pa-engine のオーディオスレッドが notify() で知らせ、プラグインのホスト（pa-plugin-host）の
// 処理のスレッドが wait_for() で待つ。オーディオスレッドは待たないので、逆向きの合図はない
// （ホストの応答は共有メモリの番号をオーディオスレッドが読むだけで分かる）。
// Windows は名前付きの自動リセットのイベント、Linux の CI は POSIX の名前付きセマフォで実装する。
#pragma once

#include <chrono>

#include "vocroz/audio_core/realtime.h"

namespace vocroz::plugin_host {

/// プロセス間の合図。
class BlockSignal {
public:
    virtual ~BlockSignal() = default;

    /// 待っている側を起こす。待っている側がいなければ、次の wait_for() がすぐに戻る。
    /// 何度呼んでも、まとめて 1 回分の合図になってよい（待つ側は届いたブロックを番号で数える）。
    /// エラー時の振る舞い: 失敗しても何もしない（待つ側は制限時間で起き、番号を読み直す）。
    /// スレッド安全性: オーディオスレッドから呼び出し可能。OS の合図を送るだけで、待たない。
    virtual void notify() noexcept VOCROZ_NONBLOCKING = 0;

    /// 合図を待つ。
    /// @param timeout 待つ時間の上限
    /// @return 合図で起きたら true、制限時間を過ぎたか失敗したら false
    /// スレッド安全性:
    /// ブロックする。ホストの処理のスレッドから呼ぶ。オーディオスレッドからは呼ばない。
    [[nodiscard]] virtual bool wait_for(std::chrono::milliseconds timeout) noexcept = 0;
};

}  // namespace vocroz::plugin_host
