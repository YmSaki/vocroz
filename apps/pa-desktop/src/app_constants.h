// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa の組み立てだけで使う定数。値の根拠はそれぞれのコメントに書く。
#pragma once

#include <chrono>

namespace vocroz::pa_desktop {

/// pa-engine が「同じデータフォルダのエンジンがすでに動いている」ときに返す終了コード
/// （docs/adr/0007-launch-interface.md、docs/adr/0028-engine-assembly.md）。
inline constexpr int kEngineExitAlreadyRunning = 3;

/// エンジンを起動してから、パイプにつながるまで待つ時間。エンジンの起動はデバイスの列挙と
/// 鍵の生成で数百ミリ秒かかる。遅い PC やウイルス対策の検査でも収まるよう、長めにとる。
inline constexpr std::chrono::milliseconds kEngineStartTimeout{10000};

/// パイプへの接続を試し直す間隔。起動を待つ間にメッセージスレッドを占有しないよう、
/// 1 回の接続は短く待ち（kEngineConnectWait）、間を空けて試す。
inline constexpr std::chrono::milliseconds kEngineConnectRetryInterval{100};

/// 1 回の接続で、ビジーなパイプが空くのを待つ時間。メッセージスレッドで待つので短くする。
inline constexpr std::chrono::milliseconds kEngineConnectWait{50};

/// エンジンへの接続の手順を進める間隔。kEngineConnectRetryInterval より短くして、
/// 試し直しの間隔が手順の周期で延びないようにする。
inline constexpr std::chrono::milliseconds kAttachTickInterval{20};

/// 2 つ目の起動が、既存のインスタンスの引数のパイプにつながるまで待つ時間。既存のインスタンスは
/// 起動の直後（画面を作る前）にパイプを作るが、ミューテックスを取ってからパイプを作るまでの間に
/// 2 つ目が起動しうる。遅い PC やウイルス対策の検査でも収まるよう、エンジンの起動と同じだけ待つ
/// （docs/adr/0048-single-instance-forwarding.md）。
inline constexpr std::chrono::milliseconds kForwardConnectTimeout{10000};

/// 2 つ目の起動が、引数を渡してから受け取りの応答を待つ時間。既存のインスタンスは要求を
/// パイプの受信スレッドで検証してすぐに応答するので、ハングしているとみなすまでの時間にする。
inline constexpr std::chrono::milliseconds kForwardReplyTimeout{5000};

/// 親機の画面の大きさ。操作卓として 8 本ほどのストリップが並ぶ大きさにし、最小は
/// ストリップ 4 本とヘッダーが収まる大きさ（docs/adr/0005-ui-juce-webview.md）。
inline constexpr int kHostWindowWidth = 1280;
inline constexpr int kHostWindowHeight = 800;
inline constexpr int kHostWindowMinWidth = 960;
inline constexpr int kHostWindowMinHeight = 600;

/// ルーティングの窓の大きさ。編集の段とバスとセンドのフェーダーの段が並ぶ大きさにし、
/// 最小はミキサーの窓と同じにする（同じ画面の部品を使うため）。
inline constexpr int kRoutingWindowWidth = 1100;
inline constexpr int kRoutingWindowHeight = 760;

/// メディアの窓の大きさ。録音の区画とプレイヤーの区画を縦に並べ、ライブラリの一覧が数行見える
/// 大きさにする（docs/adr/0043-recording-and-media-player.md）。
inline constexpr int kMediaWindowWidth = 900;
inline constexpr int kMediaWindowHeight = 760;
inline constexpr int kMediaWindowMinWidth = 640;
inline constexpr int kMediaWindowMinHeight = 520;

/// 映像の窓（Production Editor）の大きさ。シーンとソースの一覧、レイヤーを並べる台と配置の欄、
/// 番組のプレビューを横に並べる大きさにする（docs/adr/0046-video-architecture.md）。
inline constexpr int kProductionWindowWidth = 1280;
inline constexpr int kProductionWindowHeight = 800;
inline constexpr int kProductionWindowMinWidth = 960;
inline constexpr int kProductionWindowMinHeight = 600;

/// コマンドの request_id の接頭辞。ミキサー、ルーティング、メディア、映像の窓は 1
/// 本のパイプを共有し、
/// エンジンの応答はどちらの窓にも届くので、窓ごとに違う値にして自分の応答を見分けさせる
/// （docs/adr/0038-routing-window.md）。
inline constexpr const char* kMixerRequestIdPrefix = "m";
inline constexpr const char* kRoutingRequestIdPrefix = "rt";
inline constexpr const char* kMediaRequestIdPrefix = "md";
inline constexpr const char* kProductionRequestIdPrefix = "pv";

/// 映像の窓を閉じたときに remote-pa がプレビューの購読をやめるコマンドの request_id の接頭辞
/// （PreviewSubscriptionGuard）。どの窓の接頭辞とも違う値にし、どの窓もその応答を無視するようにする。
/// 起動ごとに乱数を足して使う（エンジンは request_id を覚えて重複を捨てるため）。
inline constexpr const char* kPreviewGuardRequestIdPrefix = "pvg";

/// 親機モードの WebView2 のデータを置く、データフォルダの下のフォルダ名。
/// 同じデータフォルダで子機モードと同時に動かしても、ブラウザープロセスを共有しないよう分ける。
inline constexpr const char* kHostWebViewDataFolderName = "webview2-host";

/// ログファイルとクラッシュダンプの名前の基になる名前。モードごとに分け、同じデータフォルダで
/// 親機モードと子機モードを同時に動かしても、1 つのファイルを奪い合わず、ダンプの保持の件数も
/// モードごとに数えるようにする。ダンプの名前に使うので、英数字とハイフンで 16 文字までにする。
inline constexpr const char* kHostLogBaseName = "remote-pa-host";
inline constexpr const char* kClientLogBaseName = "remote-pa-client";

}  // namespace vocroz::pa_desktop
