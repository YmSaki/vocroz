# plugin-host

JUCE による VST3 のホストです。レイヤーはアダプターで、`session`、`audio-core`、`common` に依存してよいモジュールです（AGENTS.md 4.2）。
置き場所は `docs/adr/0009-beta-module-layout.md`、グラフのプラグインノードの規則は `docs/adr/0024-plugin-node-and-pdc.md`、スキャンと読み込みのポートは `docs/adr/0032-plugin-catalog-and-loader.md` で決めました。

## 責務

- スキャン結果のスキーマ（`pa-plugin-scanner` が標準出力に書く JSON）。両側で同じコードを使います（AGENTS.md 4.4）
- スキャン用ヘルパーの起動、制限時間、異常終了の判定（`scan_in_helper()`）。不良プラグインがスキャン中に落ちても止まっても、呼び出し側のプロセスは巻き込まれません
- ヘルパーの中でのファイル 1 つのスキャン（`scan_in_process()`）
- 探す場所の下の `.vst3` のファイルとバンドルの列挙と、`session` の `PluginScanner` ポートの実装（`make_helper_plugin_scanner()`）
- プラグインの読み込みと状態の保存と復元（`session` の `PluginLoader` ポート、`make_vst3_plugin_loader()`）、`audio-core` の `PluginProcessor` ポートの実装。48kHz、128 サンプルで準備し、入力 0〜2、出力 1〜2 のメインバスだけを有効にします
- プラグインのエディターを独立したネイティブウィンドウ（JUCE の `DocumentWindow`）で開く（`session` の `PluginEditorHost` ポート、`make_juce_plugin_editor_host()`）。独自の画面を持たないプラグインはパラメーターの一覧で代え、閉じても処理は続きます（`docs/adr/0041-plugin-editor-and-failure-notice.md`）

- アウトオブプロセス実行の受け渡し（`docs/adr/0063-plugin-out-of-process.md`）。`pa-engine` 側の `IsolatedPluginProcessor`（オーディオスレッドはホストを待たず、1 ブロック遅らせて結果を受け取る。遅延は `latency_samples()` に足して PDC に入る）、ホスト側の `IsolatedBlockServer`、共有メモリの形（`src/wire/isolated_block_layout.h`）、名前付きの共有メモリと合図（`make_shared_block_memory()`、`make_block_signal()`。Windows は Win32、Linux の CI は POSIX の実装）
- アウトオブプロセス実行の制御（同じ ADR）。`pa-plugin-host` との間の制御メッセージのスキーマ（`host_messages.h`。標準入出力の 1 行 1 JSON）、ホストの起動（`make_host_launcher()`。Windows は CreateProcess とジョブオブジェクト、Linux の CI は posix_spawn）、インスタンスごとにホストを起動して読み込む `PluginLoader`（`make_isolated_plugin_loader()`）、ホストの中のエディターへの振り分け（`make_isolating_editor_host()`）、ホストの中身（`IsolatedHostService`。`pa-plugin-host` はこれに JUCE のローダーとエディターのホストを注入する）

グラフへの組み込みと PDC（`audio-core`）、挿入位置、スキャン結果のキャッシュ、読み込み不可のファイルの記録（`session`）は持ちません。

## 公開 API

| ヘッダー | 内容 | JUCE |
| --- | --- | --- |
| `vocroz/plugin_host/scan_messages.h` | `PluginDescription`（`session::PluginDescription` の別名）、`ScanReport`、`serialize_scan_report()`、`parse_scan_report()` | 不要（Linux の CI でもテスト） |
| `vocroz/plugin_host/constants.h` | `kDefaultScanTimeout`（ヘルパーの制限時間の既定値、30 秒）、アウトオブプロセスの遅れ（`kIsolationDelaySamples`）と失敗の基準 | 不要 |
| `vocroz/plugin_host/isolated_block_channel.h`、`isolated_plugin_processor.h`、`isolated_block_server.h`、`ports/block_signal.h`、`ports/shared_block_memory.h` | アウトオブプロセスの受け渡し | 不要（Linux の CI でもテスト） |
| `vocroz/plugin_host/factories.h` | `scan_in_helper()`、`scan_in_process()`、`make_helper_plugin_scanner()`、`make_vst3_plugin_loader()`、`make_juce_plugin_editor_host()` | 必要（`VOCROZ_WITH_JUCE` が ON のときだけ） |
| `vocroz/plugin_host/factories.h` | `make_shared_block_memory()`、`make_block_signal()`、`make_host_launcher()`、`make_isolated_plugin_loader()`、`make_isolating_editor_host()` | 不要 |
| `vocroz/plugin_host/host_messages.h`、`isolated_host_service.h`、`ports/host_process.h` | `pa-plugin-host` との制御メッセージ、ホストの中身、ホストのプロセスのポート | 不要（Linux の CI でもテスト） |

### 使い方（pa-engine のコントロールスレッド）

```cpp
using namespace vocroz;

// スキャン: ファイル 1 つにつきヘルパーを 1 回起動する。どのファイルを再スキャンするかは session が決める。
auto scanner = plugin_host::make_helper_plugin_scanner(helper_exe, {vst3_dir},
                                                       plugin_host::kDefaultScanTimeout);
session::PluginCatalog catalog(*scanner, catalog_store);
catalog.load();
catalog.begin_rescan();
while (catalog.scan_next() == session::PluginScanProgress::kMore) { /* 合間に他の処理を回す */ }

// 読み込みとエディターは JUCE のメッセージスレッド（pa-engine では ADR-0039 の専用のスレッド）で扱う。
auto loader = plugin_host::make_vst3_plugin_loader();
auto plugin = loader->load(catalog.available_plugins()[0]);
if (plugin) {
    graph.nodes.push_back(audio_core::NodeSpec::make_plugin(NodeId{10}, plugin.value()->processor()));
    auto state = plugin.value()->save_state();  // セッションの保存に使う
}

auto editors = plugin_host::make_juce_plugin_editor_host();
(void)editors->open(*plugin.value(), "EQ - Vocal");
editors->close(*plugin.value());  // インスタンスを破棄する前に閉じる
```

## 設計上の注意

- JUCE のモジュールは、共通の `vocroz::juce`（`cmake/juce.cmake`）に 1 回だけコンパイルしたものを使います。webui と device も同じものを使い、1 つのバイナリで JUCE のシンボルが重複しないようにしています（`docs/adr/0034-single-juce-target.md`）。処理（`JucePluginProcessor`）は GUI を含まない `juce_audio_processors_headless` のヘッダーだけを読み、エディターのウィンドウだけが `juce_audio_processors` と `juce_gui_basics` を読みます
- エディターのウィンドウは、プラグインの処理を `std::shared_ptr` で持ちます。VST3 のエディターはプラグインより先に破棄する必要があるので、インスタンスやグラフが先に手放しても、ウィンドウを閉じるまでプラグインを生かします
- プラグインの例外は捕まえて、以降は `kFailed` を返し続けます（グラフ側でそのノードは無音になります）。アクセス違反などの構造化例外は捕まえられないので、クラッシュ隔離はアウトオブプロセス実行（`docs/adr/0063-plugin-out-of-process.md`）で扱います
- プラグインに渡す MIDI は、1 回の処理につき `kMaxMidiEventsPerProcess`（8,192 件）までを構築時に確保した `MidiBuffer` に積み、オーディオスレッドでは確保しません。超えたブロックは、Note Off やサステインのオフなど止める側のイベントを優先して残し、音残りを防ぎます
- `MidiBuffer::addEvent()` は挿入位置を先頭から探すので、件数の 2 乗の時間がかかります（Panic の 2,064 件で約 4.5 ms と、1 ブロックの約 2.7 ms を超えます）。イベントはサンプル位置の昇順で届くので、`MidiBuffer` と同じ形式で末尾に直接書き足しています。この形式は JUCE の内部の取り決めなので、JUCE を上げたら `JucePluginProcessorTest.PluginReadsBackTheSameMidiEventsInOrder` で確かめます
- `pa-plugin-scanner` は Windows のエラー報告のダイアログを出さないようにしています。出すとダイアログが閉じられるまで終わらず、制限時間まで待つことになるためです

## テスト

- `scan_messages_test`: スキーマの往復と、不良ヘルパーの出力の拒否
- `juce_helper_scan_test`: `tests/fake_plugin_scanner.cpp`（落ちる、止まる、壊れた出力を書くヘルパー）で、呼び出し側が落ちず、原因ごとの失敗が返ること
- `juce_plugin_processor_test`: JUCE の `AudioPluginInstance` のフェイクで、チャンネル構成と遅延の報告、その場での処理、例外の後に失敗を返し続けること
- `plugin_file_finder_test`: 一時ディレクトリで、`.vst3` のファイルとバンドルの列挙、バンドルの中の更新の検出
- `juce_plugin_editor_host_test`: フェイクのプラグインで、インスタンスごとに 1 つのウィンドウ、パラメーターの一覧での代替、例外を送出するプラグインで失敗を返すこと、閉じても処理が続くこと、ウィンドウがプラグインを生かすこと。ウィンドウを作るので、手元の Linux では `xvfb-run` で動かします
- `juce_helper_plugin_scanner_test`: ヘルパーの失敗の区分の写し方と、`PluginCatalog` と組み合わせて落ちるファイルを記録しながらスキャンを続けること
- `isolated_plugin_processor_test`、`isolated_block_server_test`、`isolated_block_channel_test`: フェイクの共有メモリと合図で、1 ブロックの遅れ（ブロックの長さが変わっても一定）、間に合わなかったブロックの無音と MIDI の持ち越し、遅れが続いたとき、ホストの喪失、プラグインの失敗、依頼の中身の検査
- `shared_objects_test`: 共有メモリと合図の実装。Linux では試験用のホスト（`tests/fake_isolated_plugin_host.cpp`）を別プロセスで起動し、受け渡し、異常終了、停止、プラグインの失敗を確かめる
- `host_messages_test`: 制御メッセージの往復と、壊れた行、版の違い、範囲外の値、名前空間を抜ける名前の拒否
- `isolated_host_service_test`: フェイクのローダーとエディターのホストで、読み込みと共有メモリのブロックの処理、状態とエディターの依頼、オペレーターがエディターを閉じた知らせ、順序の誤り
- `isolated_plugin_loader_test`: 試験用のホスト（`tests/fake_plugin_host_service.cpp`。本物と同じ `IsolatedHostService` にフェイクを注入したもの）を本物のランチャーで別プロセスに起動し、読み込みと 1 ブロックの遅延、状態とエディターの依頼、読み込み中と処理中にホストが落ちる、止まるときの失敗を確かめる。Windows の CI でも同じテストを動かす
- `isolating_editor_host_test`: インプロセスのインスタンスの振り分け
- `midi_budget_test`、`shared_object_name_test`: 上限を超えた MIDI の絞り方と、共有オブジェクトの名前の規則
- `juce_plugin_instance_test`: 状態の保存と復元の往復と、プラグインの例外で失敗を返すこと

JUCE を使うテストは Windows の CI で実行します。Linux で `-DVOCROZ_WITH_JUCE=ON` にするときは、`vocroz::juce` が WebKitGTK と GTK を要求します。

## 依存してよいモジュール

`session`、`audio-core`、`common`
