# video

映像のドメインのモジュール（`docs/adr/0046-video-architecture.md`）。
ソース、レイヤー、シーン、キャンバスの値と編集の規則、合成の配置、ソースを見失ったときの扱い、
音声のサンプル時刻と QPC の対応づけ、映像のフレームを落とす規則を、OS に依存せずに持つ。
あわせて、`pa-engine` と `pa-video`（映像の処理のプロセス）の間のメッセージと共有メモリの形式を持つ。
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
- 録画と外部出力の音声を `pa-engine` から `pa-video` へ渡す共有メモリのリング（`AudioFeedRing`）。オーディオスレッドが書き、`pa-video` のエンコードスレッドが読むロックフリーの SPSC。満杯なら書き手は待たずに捨てて数える。ブロックの先頭のサンプル位置と、サンプル位置と QPC の組（seqlock）を添える
- `pa-engine` と `pa-video` の間の制御のパイプのメッセージと、その JSON の検証（`src/wire/link_message_codec`）。
  `pa-video` から `hello`、`heartbeat`、`source_status`（ソースの取り込みの状態）、`preview`（プレビューの JPEG の Base64）、
  `pa-engine` から `shutdown`、`state`（番組の状態）、`set_preview`（プレビューの購読）。番組の状態は `VideoProduction` と同じ規則で検証する
- `pa-video` へ送る番組の状態: `VideoProgramState`、`make_program_state()`。キャンバス、すべてのソース、番組のシーン、メディアフォルダ
- `pa-video` の中のパイプライン: `VideoPipeline`。コントロールスレッドが番組の状態に合わせてソースの取り込みを始め、やめ
  （`FrameSourceFactory`）、合成スレッドが周期ごとに最新のフレームを集めて合成し（`Compositor`）、エンコーダーの待ち行列
  （`ComposedFrameQueue`、2 フレーム）とプレビュー（`PreviewEncoder`、10 fps まで）へ渡す。合成スレッドはほかのスレッドを待たず、
  設定は `try_lock` で取り込む。GPU のデバイスが失われたら知らせ、コントロールスレッドが部品を作り直す

持たない責務: コマンドの適用と UI への通知（`session`）、UI とのメッセージの形式（`control-protocol`）、
画面の取り込み、合成、エンコード、ファイル、配信の実装（`video-io`）。

## 公開 API

| ヘッダー | 内容 | オーディオスレッド |
| --- | --- | --- |
| `vocroz/video/video_source.h`、`video_layer.h`、`video_scene.h`、`video_canvas.h`、`geometry.h` | 値の型 | 対象外 |
| `vocroz/video/source_status.h` | `VideoSourceStatus`、`SourceStatusEvent`、`next_source_status()` | 対象外 |
| `vocroz/video/video_production.h` | `VideoProduction`、`VideoEditError`、`ProductionChange`、`ProductionSnapshot` | 対象外 |
| `vocroz/video/composition_plan.h` | `plan_composition()`、`LayerPlacement` | 対象外 |
| `vocroz/video/sample_clock_mapper.h` | `SampleClockMapper`、`fit_clock_map()` | 対象外 |
| `vocroz/video/frame_drop_policy.h` | `FrameDropPolicy`、`CompositionClock` | 対象外 |
| `vocroz/video/frame_ref.h`、`video_io_error.h`、`constants.h` | フレームの参照、ポートのエラー、上限と単位 | 対象外 |
| `vocroz/video/ports/` | `FrameSource`、`FrameSourceListener`、`FrameSourceFactory`、`CaptureTargetCatalog`、`Compositor`、`PreviewEncoder`、`VideoEncoder`、`AudioEncoder`、`RecordingFile`、`StreamPublisher` | 対象外 |
| `vocroz/video/program_state.h` | `VideoProgramState`、`make_program_state()` | 対象外 |
| `vocroz/video/video_pipeline.h` | `VideoPipeline`、`PipelineStats`、`SourceReport` | 対象外（`pa-video` のコントロールスレッドと合成スレッド） |
| `vocroz/video/composed_frame_queue.h` | `ComposedFrameQueue`、`ComposedFrame`（合成スレッドからエンコードスレッドへの待ち行列。満杯なら待たずに捨てる） | 対象外 |
| `vocroz/video/audio_feed_ring.h` | `AudioFeedRing`（共有メモリの上のリングの作成と検証。`required_bytes()`、`create()`、`attach()`、`dropped_blocks()`）、`AudioFeedError`、リングの大きさの定数 | 対象外（コントロールスレッドで作る） |
| `vocroz/video/audio_feed_writer.h` | `AudioFeedWriter`（`audio_core::TimedAudioStreamSink` の実装。`pa-engine` のストリームタップの渡し先） | `push_stereo()` だけ呼び出し可能 |
| `vocroz/video/audio_feed_reader.h` | `AudioFeedReader`、`AudioFeedBlock`（`pa-video` の読み手。`read()`、`read_anchor()`、`dropped_blocks()`） | 対象外 |
| `vocroz/video/link_messages.h` | `VideoHello`、`VideoHeartbeat`、`VideoSourceReport`、`VideoPreviewFrame`、`VideoShutdown`、`VideoStateUpdate`、`VideoPreviewRequest`、`kHeartbeatInterval`（500 ms）、`kHeartbeatTimeout`（3 秒）、`kLinkProtocolVersion`（2） | 対象外 |
| `vocroz/video/link_codec.h` | `encode_video_to_engine()`、`decode_video_to_engine()`、`encode_engine_to_video()`、`decode_engine_to_video()`、`make_preview_frame()`、`LinkDecodeError` | 対象外 |

### 共有メモリのリング

- 大きさは 128 フレームのスロットを 750 個（48 kHz で 2 秒分）。`pa-video` が 2 秒読まなければ、それ以降のブロックは捨てて数える。
- 書き手は書き込みの位置を自分で持ち、共有メモリの値を信用しない。`pa-video` が壊れた値を書いても、オーディオスレッドが範囲の外を書くことはない。
- 書き手は読み手の位置から容量より先には書かないので、読み手が読んでいるスロットが上書きされることはない。読み手は、書き込みの位置が容量より先にある（値が壊れている）ときは中身を信用せず、書き込みの位置まで飛ばす。

## 依存してよいモジュール

`audio-core`、`common`（AGENTS.md 4.2）。外部ライブラリは nlohmann/json（`pa-engine` と `pa-video` の間のメッセージだけ）を使う。

## テスト

`tests/` の単体テストは Linux の CI で動く。ポートのフェイクは `tests/fakes/`（`vocroz_video_fakes`）に置き、
`fakes_test.cpp` でフェイク自体の振る舞いを確かめる。

- `tests/audio_feed_ring_test.cpp`: 作成と検証、書き込みと読み込み、満杯のときの捨て方、Mixer のグラフからの書き込み
- `tests/audio_feed_concurrency_test.cpp`: 読み手が止まっても書き手が待たないこと、並行して読んでもブロックが欠けたり混ざったりしないこと
- `tests/link_message_codec_test.cpp`: メッセージの往復、不正な JSON と規則に合わない状態の拒否、上限まで詰めた状態とプレビューが 1 つのメッセージに収まること
- `tests/program_state_test.cpp`: `pa-video` へ送る状態の作り方
- `tests/video_pipeline_test.cpp`: 合成の周期、シーンの切り替え、配置と Z-order、喪失したソース、フレームを捨てる規則、プレビューの頻度、デバイスの喪失からの作り直し
- `tests/composed_frame_queue_test.cpp`、`tests/base64_utils_test.cpp`: 待ち行列と Base64
- `tests/fuzz/link_codec_fuzz.cpp`: メッセージのデコードのファジング
