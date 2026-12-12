// SPDX-License-Identifier: AGPL-3.0-only
//
// plugin-host
// のアダプターを作る関数。具象クラスは公開せず、ここの関数だけを公開する（AGENTS.md 5.1）。 JUCE
// を使う関数は、VOCROZ_WITH_JUCE が ON のときだけある。共有メモリと合図（アウトオブプロセスの
// 受け渡し。docs/adr/0063-plugin-out-of-process.md）は JUCE を使わず、Windows では Win32、
// Linux の CI では POSIX で実装する。
#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/plugin_host/ports/block_signal.h"
#include "vocroz/plugin_host/ports/shared_block_memory.h"
#include "vocroz/plugin_host/scan_messages.h"
#include "vocroz/session/ports/plugin_editor_host.h"
#include "vocroz/session/ports/plugin_loader.h"
#include "vocroz/session/ports/plugin_scanner.h"

namespace vocroz::plugin_host {

/// 名前付きの共有オブジェクト（共有メモリと合図）を作るか、開くか。
enum class SharedObjectMode {
    kCreate,  ///< 新しく作る（pa-engine 側）。同じ名前のものがあれば失敗にする
    kOpen,  ///< 作られたものを開く（ホスト側）
};

/// 名前付きの共有オブジェクトを作れない、開けない理由。
enum class SharedObjectError {
    kInvalidName,  ///< 名前が使えない（英数字、'-'、'_' の 1〜64 文字でない）
    kAlreadyExists,  ///< 作ろうとした名前のものがすでにある（名前の衝突か、横取り）
    kNotFound,     ///< 開こうとした名前のものがない
    kSystemError,  ///< OS の呼び出しが失敗した
};

/// 名前付きの共有メモリを作るか開く。
/// Windows はページファイルを裏付けにしたファイルマッピング（Local\ の名前空間）、それ以外は
/// POSIX の共有メモリ（Linux の CI で単体テストするための実装。製品には含めない）。
/// @param name  名前（英数字、'-'、'_' の 1〜64 文字）。推測されにくい乱数を含めること
/// @param bytes 大きさ。開くときは、作ったときと同じ大きさを渡す
/// @param mode  作るか開くか
/// @return 共有メモリ。破棄すると対応付けを外す（作った側は名前も消す）。失敗なら理由
/// スレッド安全性: オーディオスレッド外で呼ぶ。
[[nodiscard]] common::Result<std::unique_ptr<SharedBlockMemory>, SharedObjectError>
make_shared_block_memory(std::string_view name, std::size_t bytes, SharedObjectMode mode);

/// 名前付きの合図を作るか開く。
/// Windows は自動リセットのイベント（Local\ の名前空間）、それ以外は POSIX の名前付きセマフォ
/// （Linux の CI で単体テストするための実装。製品には含めない）。
/// @param name 名前（英数字、'-'、'_' の 1〜64 文字）。Windows では共有メモリと合図が同じ名前空間に
///             入るので、共有メモリとは別の名前にすること
/// @param mode 作るか開くか
/// @return 合図。失敗なら理由
/// スレッド安全性: オーディオスレッド外で呼ぶ。
[[nodiscard]] common::Result<std::unique_ptr<BlockSignal>, SharedObjectError> make_block_signal(
    std::string_view name, SharedObjectMode mode);

/// ヘルパーでのスキャンが失敗した理由。どれも、そのファイルを読み込み不可として記録する理由になる。
enum class HelperScanError {
    kLaunchFailed,  ///< ヘルパーを起動できなかった（ヘルパーの実行ファイルがない、など）
    kCrashed,  ///< ヘルパーが異常終了した（不良プラグインがスキャン中に落ちた）
    kTimedOut,  ///< 制限時間内に終わらなかった（不良プラグインがスキャン中に止まった）
    kInvalidOutput,  ///< 出力がスキャン結果のスキーマに合わない
};

/// プラグインファイル 1 つを、別プロセスのヘルパー（pa-plugin-scanner）でスキャンする。
/// 不良プラグインがスキャン中に落ちても止まっても、呼び出し側のプロセスは巻き込まれない。
/// 制限時間を過ぎたら、ヘルパーを強制終了する。
/// @param helper ヘルパーの実行ファイル
/// @param plugin_file スキャンするプラグインファイル（VST3 のバンドルかファイル）
/// @param timeout 制限時間
/// @return スキャン結果。失敗なら HelperScanError
/// スレッド安全性: ブロックする。コントロールスレッドか専用のスレッドから呼ぶ。
/// オーディオスレッドからは呼ばない。
[[nodiscard]] common::Result<ScanReport, HelperScanError> scan_in_helper(
    const std::filesystem::path& helper, const std::filesystem::path& plugin_file,
    std::chrono::milliseconds timeout);

/// プラグインファイル 1 つを、このプロセスの中でスキャンする。
/// 不良プラグインはこのプロセスごと落とすので、pa-plugin-scanner の中でだけ呼ぶ。
/// @param plugin_file スキャンするプラグインファイル
/// @return スキャン結果。プラグインでないファイルなら空の結果
/// スレッド安全性: JUCE のメッセージスレッドから呼ぶ。
[[nodiscard]] ScanReport scan_in_process(const std::filesystem::path& plugin_file);

/// スキャン用ヘルパーでスキャンする PluginScanner を作る。
/// directories の下の .vst3 のファイルとバンドルを列挙し、ファイルごとに scan_in_helper()
/// でスキャンする。
/// @param helper ヘルパーの実行ファイル（pa-plugin-scanner）
/// @param directories 探す場所
/// @param timeout ファイル 1 つの制限時間（既定値は constants.h の kDefaultScanTimeout）
/// @return スキャナー
/// スレッド安全性: 返したスキャナーは PluginCatalog と同じスレッドから使う。
[[nodiscard]] std::unique_ptr<session::PluginScanner> make_helper_plugin_scanner(
    std::filesystem::path helper, std::vector<std::filesystem::path> directories,
    std::chrono::milliseconds timeout);

/// VST3 のプラグインをこのプロセスの中に読み込む PluginLoader を作る（信頼済みインプロセス）。
/// 読み込んだプラグインは、エンジン内部のサンプルレートとブロック長で処理の準備を済ませる。
/// サイドチェインなどのメイン以外のバスは無効にし、エフェクトはステレオ入出力を、
/// それができなければモノラル入力とステレオ出力、モノラル入出力の順に選ぶ。
/// @return ローダー
/// スレッド安全性: 返したローダーは JUCE のメッセージスレッドから使う。
[[nodiscard]] std::unique_ptr<session::PluginLoader> make_vst3_plugin_loader();

/// プラグインのエディターを、独立したネイティブウィンドウ（JUCE の DocumentWindow）で開く
/// PluginEditorHost を作る。make_vst3_plugin_loader() で読み込んだインスタンスを扱う。
/// 独自の画面を持たないプラグインは、パラメーターの一覧の画面で代える。
/// ウィンドウを閉じても、プラグインの処理は続く（docs/adr/0041-plugin-editor-and-failure-notice.md）。
/// @return エディターのホスト
/// スレッド安全性: 返したホストは JUCE のメッセージスレッドで作り、使い、破棄する。
[[nodiscard]] std::unique_ptr<session::PluginEditorHost> make_juce_plugin_editor_host();

}  // namespace vocroz::plugin_host
