# video

映像のドメインのモジュール（`docs/adr/0046-video-architecture.md`）。
ソース、レイヤー、シーン、キャンバスの値と編集の規則、合成の配置、ソースを見失ったときの扱い、
音声のサンプル時刻と QPC の対応づけ、映像のフレームを落とす規則を、OS に依存せずに持つ。
OS の API と JUCE は呼ばず、捕まえる、合成する、エンコードする、書く、送る処理はポートの先（映像のプロセス）に置く。

## 責務

- 値の型: `VideoSource`（静止画、ウィンドウ、ディスプレイ）、`VideoLayer`、`VideoScene`、`VideoCanvas`（1920x1080 か 1280x720、30 か 60 fps）
- 編集の規則と revision: `VideoProduction`。ID、名前、パス、レイヤーの位置と大きさと切り抜きの検証、件数の上限、
  プログラムのシーンの切り替え（null は黒の画面）、出力中のシーンの削除の拒否、ソースの削除でのレイヤーの削除、保存と復元
- ソースの状態: `PENDING`、`ACTIVE`、`LOST`、`UNSUPPORTED` の遷移表（`src/state/source_state_machine`）。
  `LOST` から抜けるのは、捕まえる対象を設定し直すか、映像のプロセスを起動し直したとき（`Reset`）だけで、
  別のウィンドウやディスプレイへ暗黙に切り替えない
- 合成の配置: `plan_composition()`。キャンバスに対する比をピクセルに直し、切り抜きと画面外の部分を落とす
- A/V 同期: `SampleClockMapper`。直近 2 秒の (QPC, サンプル時刻) の組から最小二乗で直線を当て、フレームの QPC を音声のサンプル時刻に写す
- フレームを落とす規則: `FrameDropPolicy`、`CompositionClock`。合成が遅れたら最新のティックだけを合成する、
  エンコーダーのキューは 2 フレームまで、録音の書き出しが 4 秒止まったら失敗とみなす、配信が詰まったら次の IDR まで落とす

持たない責務: コマンドの適用と UI への通知（`session`）、メッセージの形式（`control-protocol`）、
画面の取り込み、合成、エンコード、ファイル、配信の実装（映像のプロセスのアダプター）。

## 公開 API

| ヘッダー | 内容 |
| --- | --- |
| `vocroz/video/video_source.h`、`video_layer.h`、`video_scene.h`、`video_canvas.h`、`geometry.h` | 値の型 |
| `vocroz/video/source_status.h` | `VideoSourceStatus`、`SourceStatusEvent`、`next_source_status()` |
| `vocroz/video/video_production.h` | `VideoProduction`、`VideoEditError`、`ProductionChange`、`ProductionSnapshot` |
| `vocroz/video/composition_plan.h` | `plan_composition()`、`LayerPlacement` |
| `vocroz/video/sample_clock_mapper.h` | `SampleClockMapper`、`fit_clock_map()` |
| `vocroz/video/frame_drop_policy.h` | `FrameDropPolicy`、`CompositionClock` |
| `vocroz/video/frame_ref.h`、`video_io_error.h`、`constants.h` | フレームの参照、ポートのエラー、上限と単位 |
| `vocroz/video/ports/` | `FrameSource`、`FrameSourceListener`、`CaptureTargetCatalog`、`Compositor`、`PreviewEncoder`、`VideoEncoder`、`AudioEncoder`、`RecordingFile`、`StreamPublisher` |

## 依存してよいモジュール

`audio-core`、`common`（AGENTS.md 4.2）。今は `common` だけを使う。外部ライブラリは使わない。

## テスト

`tests/` の単体テストは Linux の CI で動く。ポートのフェイクは `tests/fakes/`（`vocroz_video_fakes`）に置き、
`fakes_test.cpp` でフェイク自体の振る舞いを確かめる。
