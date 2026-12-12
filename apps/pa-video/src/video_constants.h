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

/// コントロールスレッドの周期。heartbeat、番組の状態の反映、知らせの送信をこの間隔で行う。
inline constexpr std::chrono::milliseconds kControlTickInterval{5};

/// エンコードスレッドの周期。録画と外部出力の音声のリングと、合成したフレームの待ち行列
/// （2 フレーム）をこの間隔で読む。60 fps のフレームの間隔（16.7 ms）より十分に短くし、待ち行列が
/// あふれてフレームを捨てないようにする。リング（2 秒分）に対しても十分に短い。
inline constexpr std::chrono::milliseconds kEncodeTickInterval{4};

/// 録画の書き出しスレッドが、仕事がないときに次に見に行くまでの間隔。書き出しの遅れは 4 秒分まで
/// 許すので、既定のタイマーの分解能（15.6 ms）で待っても足りる。
inline constexpr std::chrono::milliseconds kWriterIdleInterval{10};

/// 外部出力の送信スレッドが、仕事がないときに次に見に行くまでの間隔。エンコードスレッドの周期
/// （kEncodeTickInterval）と同じにし、圧縮したフレームを受けてから送り出すまでの遅れを周期の分に
/// 抑える。
inline constexpr std::chrono::milliseconds kStreamIdleInterval{4};

/// pa-engine の shutdown を受けたときに、録画のファイルを閉じ終えるのを待つ上限。pa-engine が
/// pa-video の終了を待つ上限（1 秒）より短くする。間に合わなければ目印が残り、次の起動時に
/// 最後の完全な断片までに切り詰めて復旧する。
inline constexpr std::chrono::milliseconds kRecordingCloseTimeout{700};

/// pa-engine のパイプへの接続を待つ上限。pa-engine はパイプを作ってから pa-video を起動するので
/// 通常はすぐにつながる。pa-engine の起動の上限（10 秒）より短くし、つながらなければ終わって
/// pa-engine に起動し直させる。
inline constexpr std::chrono::milliseconds kConnectTimeout{5000};

/// GPU のデバイスを作れなかったときに、作り直すまでの間隔。ドライバーの更新やデバイスの喪失の
/// 直後は作れないことがあるので、間をおいて繰り返す。短すぎるとログとデバイスの作成の負荷が増え、
/// 長すぎるとプレビューと合成の戻りが遅れる。
inline constexpr std::chrono::milliseconds kRendererRetryInterval{1000};

/// 映像のフレームを捨てた数をログに出す間隔。高負荷の試験で、いつ、どれだけ捨てたかを後から
/// 読めるようにする（docs/testing/beta6-video.md）。捨てている間ずっと出るので、1 時間で 360 行に
/// 収まる長さにし、試験の 1 分ごとの区切りより細かくする。
inline constexpr std::chrono::milliseconds kFrameStatsLogInterval{10000};

}  // namespace vocroz::pa_video
