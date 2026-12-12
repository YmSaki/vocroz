// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine の組み立てで使う定数。値の根拠は docs/adr/0028-engine-assembly.md。
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vocroz::engine {

/// 終了コード（docs/adr/0007-launch-interface.md）。
inline constexpr int kExitOk = 0;
/// 起動後の致命的なエラー。原因はログに書く。
inline constexpr int kExitFatal = 1;
/// 引数の誤り。
inline constexpr int kExitUsage = 2;
/// 同じデータフォルダのエンジンがすでに動いている。remote-pa はそのエンジンにつなげばよいので、
/// 「既存のインスタンスに任せて終了した」の 3 を使う。
inline constexpr int kExitAlreadyRunning = 3;

/// コントロールスレッドの周期処理の間隔。session の tick() は 100 ms〜1 s で呼ぶ約束で、
/// メーターは 10〜30 Hz で送る。メーターに合わせた 50 ms（20 Hz）で回し、tick() も同じ周期で呼ぶ。
inline constexpr std::chrono::milliseconds kControlTickInterval{50};

/// session の tick() を呼ぶ間隔。招待の期限と再接続の猶予は秒単位なので、100 ms で足りる。
inline constexpr std::chrono::milliseconds kSessionTickInterval{100};

/// セッションも UI もない状態がこの時間続いたら、エンジンを終了する。
/// remote-pa を閉じたあとにエンジンだけが残り続けないようにする。UI が落ちて利用者が
/// remote-pa を起動し直すまでの時間より十分に長くし、起動し直した UI がつながる前に
/// 終わってしまわないようにする。
inline constexpr std::chrono::seconds kIdleShutdownTimeout{30};

/// ミキサーのフェーダーとメーターの数。ストリップ 64 本、Master 1、ルーティングのバス 32 本、
/// 音源 8 つ、センド 128 本の合計（233）に足りる 2 のべき乗。メーターはストリップ、Master、
/// バス、音源と、出力の 32 個を足しても足りる。
inline constexpr std::size_t kMixerFaderCapacity = 256;
inline constexpr std::size_t kMixerMeterCapacity = 256;

/// クラッシュダンプのファイル名の接頭辞にするプロセス名（<data-dir>\crash\pa-engine-*.dmp）。
/// remote-pa のダンプと同じフォルダに置くので、名前で見分ける（docs/adr/0028-engine-assembly.md）。
inline constexpr std::string_view kCrashDumpProcessName = "pa-engine";

/// 同時に持つ子機との接続の上限。ストリップの上限（64 本）と同じにする。張り直しの途中の古い接続も
/// 数えるので、上限に達したら新しい鍵交換を受け付けない（古い接続が閉じれば空く）。閉じている途中の
/// 接続と、同じ送信元が張り直した承認前の接続（置き換えて閉じる）は数えない。
inline constexpr std::size_t kMaxPeerConnections = 64;

/// コントロールスレッドからネットワーク受信スレッドへの指示（接続の追加、承認、送信ミュート、
/// 取り外し）のキューの長さ。接続ごとに数個しか積まないので、上限の接続数の 4 倍で足りる。
/// 満杯なら次の周期で積み直す。
inline constexpr std::size_t kReceiveCommandCapacity = 256;

/// ネットワーク受信スレッドを起こすデータグラムを自分のポートへ送る間隔。受信スレッドは
/// データグラムが届くまで待つので、子機の音が途絶えたときの信号状態の判定（500 ms で NO_SIGNAL）
/// と指示の反映が、データグラムの来ない間も遅れないようにする。
/// 間隔は判定の粒度（100 ms 程度）に合わせる。
inline constexpr std::chrono::milliseconds kReceiveWakeInterval{100};

/// MIDI 入力ポートの一覧を読み直す間隔。抜き差しした MIDI デバイスを、この間隔のうちに開く。
/// 一覧は JUCE のメッセージループが更新するキャッシュから返るので、読み直しは軽い。
/// 演奏の途中で挿し直したときに、待たされたと感じない程度にする。
inline constexpr std::chrono::milliseconds kMidiDeviceScanInterval{1000};

/// 回線の観測値（link_stats）を UI へ送る間隔。オペレーターが値を読んで目標レイテンシーを
/// 判断するには十分で、メーター（10〜30 Hz）ほど IPC と再描画の負荷をかけない約 1 Hz にする
/// （docs/adr/0037-latency-target-and-link-stats.md）。
inline constexpr std::chrono::milliseconds kLinkStatsInterval{1000};

/// 自動ポート開放で希望する割り当ての寿命。docs/adr/0021-udp-socket-and-nat-traversal.md の
/// 1 時間。エンジンが落ちて解除できなくても、ルーターの転送はこの時間で消える。
inline constexpr std::chrono::seconds kPortMappingLifetime{3600};

/// 自動ポート開放の更新の間隔の下限。ルーターが寿命をごく短く返しても、ゲートウェイへの依頼を
/// 詰めて送り続けないようにする。PCP と NAT-PMP の 1 回の試行（最大 1.75 秒）より十分長くする。
inline constexpr std::chrono::seconds kMinPortMappingRefreshInterval{10};

/// ランデブーサーバーの UDP のポート。infra/rendezvous の既定値で、
/// 子機の client_constants.h と同じ値。
inline constexpr std::uint16_t kRendezvousUdpPort = 3478;

/// Master とバスを録るトラックのチャンネル数。Master とバスはステレオで鳴らすので、そのまま録る
/// （docs/adr/0043-recording-and-media-player.md）。
inline constexpr std::size_t kBusRecordingChannels = 2;

/// ディスク I/O スレッドが録音の書き出しと再生の先読みを回す間隔。録音トラックのリングバッファ
/// （audio-core の既定で 4 秒）と再生の先読み（2 秒）に対して十分に短く、1
/// 周期のファイルの読み書きが まとまった量になる長さにする。
inline constexpr std::chrono::milliseconds kDiskIoInterval{10};

/// 録音を止めてから、オーディオスレッドが録音タップを使い終えるのを待つ上限。出力デバイスが
/// 回っていれば 1 回のコールバック（数 ms）で落ち着くので、それより十分に長くする。過ぎたら
/// 出力デバイスが止まっている（録音タップに書くスレッドがない）とみなしてファイルを閉じる。
inline constexpr std::chrono::seconds kRecordingFinishTimeout{1};

}  // namespace vocroz::engine
