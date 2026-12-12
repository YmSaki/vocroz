# A/V 同期の試験パターンと計測

## この文書について

Issue #144 の試験ツールで、Beta6 の音声と映像の同期を数値で確認します。CI の `av_sync_tests` では既知のずれを入れたファイルを生成し、計測値と照合します。

## パターンを作る

```sh
build/tests/tools/vocroz-av-sync generate --out-dir /tmp/av-sync-check --audio-offset-ms 40
```

| 引数 | 意味 | 既定値 |
| --- | --- | --- |
| `--out-dir` | 2 ファイルを書き出すディレクトリ | 必須 |
| `--seconds` | 全体の長さ（秒） | 10 |
| `--fps` | 毎秒のフレーム数 | 60 |
| `--interval-ms` | 発光間隔（ms） | 1000 |
| `--audio-offset-ms` | 音を遅らせる時間（ms）。負なら早めます | 0 |

生成に成功すると、4:2:0 の映像 `av-sync-pattern.y4m` と 16 ビットモノラル PCM の音声 `av-sync-pattern.wav` ができます。既定のパターンは 1 秒目から光ります。

## ずれを測る

```sh
build/tests/tools/vocroz-av-sync measure --video /tmp/av-sync-check/av-sync-pattern.y4m --audio /tmp/av-sync-check/av-sync-pattern.wav
```

```text
pairs=9
unmatched_video=0
unmatched_audio=0
min_ms=40.02
max_ms=40.02
mean_ms=40.02
median_ms=40.02
p95_abs_ms=40.02
```

光った時刻を音の立ち上がり時刻から引いています。正の値は音が遅れたことを示します。

## 結果の読み方

| 項目 | 意味 |
| --- | --- |
| `pairs` | 対応づけた光と音の組数 |
| `unmatched_video` | 音が対応しなかった光の数 |
| `unmatched_audio` | 光が対応しなかった音の数 |
| `min_ms`、`max_ms` | ずれの最小値と最大値 |
| `mean_ms`、`median_ms` | ずれの平均値と中央値 |
| `p95_abs_ms` | ずれの絶対値の 95 パーセンタイル |

対応しなかったイベントがあれば、光や音の取りこぼし、録画の輝度や音量がしきい値に届いているかを確認します。映像の時間分解能は 1 フレームで、60 fps なら約 16.7 ms です。

## 録画ファイル（MP4）を測る

`pa-video` の録画ファイル（fragmented MP4、`docs/adr/0046-video-architecture.md`）は、ffmpeg で映像を Y4M に、音声を WAV に書き出してから測ります。
書き出した Y4M と WAV は先頭が 0 秒にそろうとは限らないので、`--mp4` に同じ録画ファイルを渡します。
ツールが MP4 の目次（各フレームの表示時刻と、音声の先頭の時刻）を読み、光った時刻をフレームの表示時刻で、音の時刻を音声の先頭の時刻の分だけずらして測ります。

```sh
ffmpeg -i 01-Program.mp4 -map 0:v:0 -fps_mode passthrough -pix_fmt yuv420p -f yuv4mpegpipe /tmp/v.y4m
ffmpeg -i 01-Program.mp4 -map 0:a:0 -ac 1 -c:a pcm_s16le /tmp/a.wav
build/tests/tools/vocroz-av-sync measure --video /tmp/v.y4m --audio /tmp/a.wav --mp4 01-Program.mp4
```

- `-fps_mode passthrough` を付けます。付けないと ffmpeg が捨てられたフレームを複製して埋め、Y4M のフレームの数が MP4 と合わなくなります。数が合わなければツールはエラーで終わります。
- WAV には AAC のエンコーダーの先頭の遅れ（priming）を除いた音声が入ります。除いたかどうかは ffmpeg が MP4 の編集リストで判断します。
- 異常終了から復旧したファイルも同じ手順で測れます。

ADR-0046 の許容値は、中央値が ±20 ms 以内、ずれの絶対値の 95 パーセンタイルが 40 ms 以内、1 時間の録画の最初の 1 分と最後の 1 分の中央値の差が 1 フレーム以内です。
CI の結合テスト（`tests/integration/video_recording_av_sync_test.cpp`）は、フェイクのエンコーダーで同じパターンを録画し、この許容値を確かめています。
実機での手順は `docs/testing/beta6-video.md` の B6-17（録画）と B6-21（外部出力）にあります。

## まだできないこと

高負荷を作る手段は `docs/testing/beta6-video.md` の V5.3 の試験 6 を使います。
`pa-engine` の XRUN をログに記録する仕組みはまだありません。
画面にパターンを表示するには、Y4M を扱えるプレーヤーを使います。再生映像をキャプチャした場合、プレーヤー自身の映像と音声の開始時刻の差も結果に含まれます。
