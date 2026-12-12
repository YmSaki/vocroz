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

/// アウトオブプロセスの読み込みで、ホストの返事を待つ上限の既定値。ホストの起動とプラグインの
/// 読み込みを含む。大きなサンプルライブラリを持つ VSTi は読み込みに 10 秒を超えることがあるので、
/// スキャンの制限時間（kDefaultScanTimeout）と同じだけ待つ。
inline constexpr std::chrono::milliseconds kDefaultIsolatedLoadTimeout = kDefaultScanTimeout;

/// アウトオブプロセスのプラグインの、状態の保存と復元、エディターの開閉の返事を待つ上限の既定値。
/// 待つのは JUCE のメッセージスレッドで、ほかのエディターや MIDI 入力の処理も止まるので、
/// 止まったホストに長く付き合わない。状態の保存は普通は数十 ms で済む。
inline constexpr std::chrono::milliseconds kDefaultIsolatedRequestTimeout{5000};

/// アウトオブプロセスのプラグインを破棄するとき、ホストが自分で終わるのを待つ上限の既定値。
/// 過ぎたら強制終了する。プラグインの後始末（ファイルを閉じるなど）に余裕を渡しつつ、
/// メッセージスレッドを長く止めない長さにする。
inline constexpr std::chrono::milliseconds kDefaultIsolatedShutdownGrace{1000};

/// 制御メッセージで運ぶプラグインの状態の大きさの上限（バイト）。保存する状態の上限
/// （session::kMaxPluginStateBytes）より大きな状態を持つプラグインもあるので、保存するかどうかは
/// session に任せ、ここでは不良なホストがメモリを使い尽くさない大きさで止める。
inline constexpr std::size_t kMaxHostStateBytes = std::size_t{16} * 1024 * 1024;

/// 制御メッセージ 1 行の長さの上限（バイト）。状態は 16 進数の文字列で運ぶので 2 倍になり、
/// それに記述（文字列の上限 × 5）とフィールド名が収まる余裕を足す。
inline constexpr std::size_t kMaxHostMessageBytes =
    kMaxHostStateBytes * 2 + std::size_t{1024} * 1024;

}  // namespace vocroz::plugin_host
