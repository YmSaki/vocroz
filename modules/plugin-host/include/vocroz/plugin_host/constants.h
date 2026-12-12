// SPDX-License-Identifier: AGPL-3.0-only
//
// plugin-host の利用側（コンポジションルート）が使う定数。
#pragma once

#include <chrono>
#include <cstddef>

#include "vocroz/audio_core/constants.h"

namespace vocroz::plugin_host {

/// スキャン用ヘルパーの、プラグインファイル 1 つあたりの制限時間の既定値。
/// 大きなサンプルライブラリを持つ VSTi は、初回のスキャンで読み込みに 10 秒を超えることがある。
/// 正常なプラグインを読み込み不可にしないよう、余裕を取る。
/// 一方で、止まったプラグイン 1 つで一覧の用意を何分も待たせないよう、30 秒にとどめる。
/// 決めた経緯は docs/adr/0032-plugin-catalog-and-loader.md に書いた。
inline constexpr std::chrono::seconds kDefaultScanTimeout{30};

/// アウトオブプロセスで動かすプラグインが、インプロセスより余分に遅らせるサンプル数（1 ブロック）。
/// オーディオスレッドはホストの処理を待たず、前のブロックで依頼した結果を次のブロックで受け取る。
/// ホストには 1 ブロックの周期（48 kHz、128 サンプルで約 2.67 ms）をまるごと処理の時間として渡し、
/// この遅れはプラグインの遅延に足して PDC で補正する（docs/adr/0063-plugin-out-of-process.md）。
inline constexpr std::size_t kIsolationDelaySamples = audio_core::kBlockSize;

/// ホストが間に合わなかったブロック 1 つで、遅れの点数に足す値。間に合ったブロックごとに 1 を引く。
/// 間に合わない割合が 1 / (kIsolatedLatePenalty + 1)（約 11 %）を超える状態が続くと、点数が上限に
/// 達して失敗にする。半分ほどのブロックが無音になる「途切れ途切れ」の音を出し続けないため。
inline constexpr std::size_t kIsolatedLatePenalty = 8;

/// 続けて間に合わなかったら失敗にするブロックの数（48 kHz、128 サンプルで約 500 ms）。
/// 間に合わないブロックはその場で無音にするので、失敗にするまでの長さは音の安全には関わらず、
/// 失敗として知らせて読み込み直しを求めるまでの長さだけを決める。OS のスケジューリングの一時的な
/// 停滞（数十 ms）で、本番中のプラグインを失敗にして手で読み込み直させないよう長めに取り、受信の
/// 途絶を NO_SIGNAL とみなすまでの長さ（500 ms）にそろえる。
inline constexpr std::size_t kIsolatedMaxConsecutiveLateBlocks = 188;

/// ホストの処理のスレッドが合図を待つ時間の上限。合図を取りこぼしても、この間隔で依頼を読み直す。
/// 終了の指示もこの間隔で確かめる。
inline constexpr std::chrono::milliseconds kIsolatedServePollInterval{100};

}  // namespace vocroz::plugin_host
