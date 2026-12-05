// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験用の VST3 がわざと起こす異常（落ちる、止まる）。
#pragma once

namespace vocroz::tools {

/// アクセス違反で今のプロセスを落とす。市販のプラグインの落ち方に近づけるため、abort ではなく
/// ヌルポインターへの書き込みで落とす。呼び出したスレッドから戻らない。
[[noreturn]] void crash_now() noexcept;

/// 今のスレッドを止めて戻らない。ホストの制限時間や監視で止まったことを見つけさせるために使う。
/// CPU を使い切って試験機の操作まで止めないよう、眠りながら待つ。
[[noreturn]] void hang_forever() noexcept;

}  // namespace vocroz::tools
