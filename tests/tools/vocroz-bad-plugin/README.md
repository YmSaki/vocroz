# vocroz-bad-plugin: 落ちる、固まる、遅延を報告する試験用の VST3

Beta4 のプラグインのクラッシュ隔離（スキャンのヘルパーでの読み込み不可の記録）と PDC を、市販のプラグインに頼らずに再現するための VST3 エフェクトです（Issue #170）。
製品とインストーラーには含めません。実機での使い方は [docs/testing/bad-plugin.md](../../../docs/testing/bad-plugin.md) にあります。

## ビルド

Windows で JUCE を使うビルド（`VOCROZ_WITH_JUCE=ON`、Windows では既定）のときだけ作ります。
Linux の CI は JUCE を使わないので作りません。設定ファイルのパーサー（`bad_plugin_config`）だけは JUCE を使わないので、Linux でも単体テスト（`bad_plugin_config_tests`）を動かします。

```sh
cmake --build build --config Release --target vocroz_bad_plugin_VST3
```

成果物は `build/tests/tools/vocroz_bad_plugin_artefacts/Release/VST3/vocroz-bad-plugin.vst3`（バンドルのフォルダ）です。
Windows の CI（`Windows (MSVC)`）は、このバンドルをアーティファクト `vocroz-bad-plugin-vst3` として上げます。

## 振る舞いの切り替え

入出力はモノラルかステレオ（入力と出力は同じ数）で、正常なときは報告した遅延の分だけ音を遅らせて素通しします。
報告した遅延と実際の遅れが常に一致するので、PDC が働いているかを音（録音の波形）で確かめられます。

### パラメーター（エディターで変える）

| パラメーター | 値 | 振る舞い |
| --- | --- | --- |
| `process` | `normal` | 素通し（報告した遅延の分だけ遅らせる） |
| | `crash` | 次の処理（processBlock）でアクセス違反で落ちる |
| | `hang` | 次の処理で止まり、戻らない（眠りながら待つので CPU は使い切らない） |
| `latency (samples)` | 0〜48000 | 報告する遅延（`setLatencySamples`）と実際の遅れ。上限は親機が補正できる経路の遅延の上限（48 kHz の 1 秒）に合わせた |

エディターは JUCE のパラメーターの一覧（`GenericAudioProcessorEditor`）です。
状態は保存しません（`getStateInformation` は空）。`crash` を選んだ状態をホストが保存すると、次の起動で挿した途端に落ち続けて試験機を戻せなくなるためです。初期値はいつも下の設定ファイルで決まります。

### 設定ファイル（読み込み時の異常と、パラメーターの初期値）

読み込み時の異常は、パラメーターを変える前（プラグインを作る時点）に起きるので、パラメーターでは切り替えられません。
そこで、バンドルの中の設定ファイル `vocroz-bad-plugin.vst3\Contents\Resources\vocroz-bad-plugin.txt` で切り替えます（`Resources` がなければ作る）。

- 環境変数ではなくバンドルの中のファイルにしたのは、スキャンのヘルパーは `pa-engine` から、`pa-engine` は `remote-pa` から起動され、環境変数を確実に届けにくいためです。
- バンドルの中に置くと、書き換えたときにバンドルの更新日時とサイズが変わり、`pa-engine` が次の起動か「再スキャン」でこのプラグインをスキャンし直します（`docs/adr/0032-plugin-catalog-and-loader.md`）。読み込み不可の記録も、ファイルを戻せば次のスキャンで解けます。

1 行に `key=value` を 1 つ書きます。`#` から行末はコメントです。書かなかった項目は既定値です。

```text
# 例: 挿したときに prepareToPlay で落とす
load=crash-in-prepare
latency=4800
```

| キー | 値 | 振る舞い |
| --- | --- | --- |
| `load` | `none`（既定） | 異常を起こさない |
| | `crash-on-module-load` | DLL が読み込まれた時点（静的初期化）で落ちる。ホストが記述を読むだけでも必ず起きる |
| | `crash-in-constructor` | AudioProcessor のコンストラクターで落ちる |
| | `hang-in-constructor` | AudioProcessor のコンストラクターで止まる |
| | `crash-in-prepare` | `prepareToPlay` で落ちる。スキャンでは呼ばれないので、挿したときだけ起きる |
| `process` | `normal`（既定）、`crash`、`hang` | パラメーター `process` の初期値 |
| `latency` | 0〜48000（既定 0） | パラメーター `latency (samples)` の初期値 |

ファイルに誤り（知らないキーや値、範囲外の遅延、同じキーの重複）があると、ファイル全体を無視して既定値で動き、誤りの行をデバッグ出力（`OutputDebugString`。Sysinternals の DebugView で見る）に書きます。
バンドルのビルド先（`build/` の下）には設定ファイルを置かないでください。ビルドの途中で JUCE が DLL を読み込んで記述を作るので、`crash-on-module-load` だとビルドが落ちます。

## ファイル

| ファイル | 中身 |
| --- | --- |
| `bad_plugin_config.{h,cpp}` | 設定ファイルの形式とパーサー（JUCE も OS も使わない） |
| `bad_plugin_config_test.cpp` | パーサーの単体テスト |
| `bundle_config.{h,cpp}` | バンドルの中の設定ファイルを探して読む（Win32） |
| `bad_plugin_faults.{h,cpp}` | わざと落ちる、止まる |
| `bad_plugin_processor.{h,cpp}` | JUCE の AudioProcessor とプラグインの入口 |
