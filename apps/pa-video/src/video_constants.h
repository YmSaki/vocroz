// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の終了コードと周期（docs/adr/0046-video-architecture.md）。
#pragma once

#include <chrono>

namespace vocroz::pa_video {

/// 正常終了（pa-engine の shutdown か、--version）。
inline constexpr int kExitOk = 0;
/// 動き続けられない（共有メモリやパイプにつなげない、pa-engine とのパイプが切れた）。
/// pa-engine は異常終了として扱い、上限の内で起動し直す。
inline constexpr int kExitFatal = 1;
/// 引数の誤り。
inline constexpr int kExitUsage = 2;

/// コントロールスレッドの周期。録画と外部出力の音声のリングをこの間隔で読む。
/// リング（2 秒分）に対して十分に短く、1 回に読む量がまとまる長さにする。
inline constexpr std::chrono::milliseconds kControlTickInterval{5};

/// pa-engine のパイプへの接続を待つ上限。pa-engine はパイプを作ってから pa-video を起動するので
/// 通常はすぐにつながる。pa-engine の起動の上限（10 秒）より短くし、つながらなければ終わって
/// pa-engine に起動し直させる。
inline constexpr std::chrono::milliseconds kConnectTimeout{5000};

/// GPU のデバイスを作れなかったときに、作り直すまでの間隔。ドライバーの更新やデバイスの喪失の
/// 直後は作れないことがあるので、間をおいて繰り返す。短すぎるとログとデバイスの作成の負荷が増え、
/// 長すぎるとプレビューと合成の戻りが遅れる。
inline constexpr std::chrono::milliseconds kRendererRetryInterval{1000};

}  // namespace vocroz::pa_video
