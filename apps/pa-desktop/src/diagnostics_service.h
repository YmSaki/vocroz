// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機モードと子機モードで共通の、診断レポートの作成の組み立て
// （Windows で JUCE を使うビルドだけ）。
// 判断と UI とのやり取り（DiagnosticsGate）、作成用のスレッド、
// 1 秒ごとの見回りのタイマーをまとめて持つ（docs/adr/0061-diagnostic-report-from-ui.md）。
// レポートは persistence の create_diagnostic_report() で <data-dir>/diagnostics に書き、
// 書いたファイルをエクスプローラーで開く。作成用のスレッドで行うので、メッセージスレッド（UI）と
// 音声のスレッド（子機モード）を止めない。
// モードは UI 側の経路を attach() で包み、戻り値の経路を中継（親機）か UiBridge（子機）に渡す。
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_channel.h"

#include "diagnostics_gate.h"

namespace vocroz::pa_desktop {

/// 診断レポートの作成の組み立て。
/// スレッド安全性: JUCE のメッセージスレッドで作り、使い、破棄する。
class DiagnosticsService {
public:
    /// @param data_dir データフォルダ（絶対パス）。
    ///                 ログ、設定、クラッシュダンプを読み、レポートを置く
    /// @param mode_label レポートに書く動作モード（"親機" か "子機"）
    /// @param logger ログの出力先。このオブジェクトより長く生存させる
    DiagnosticsService(std::filesystem::path data_dir, std::string mode_label,
                       common::Logger& logger);
    ~DiagnosticsService();

    DiagnosticsService(const DiagnosticsService&) = delete;
    DiagnosticsService& operator=(const DiagnosticsService&) = delete;

    /// UI 側の経路を包み、診断レポートのコマンドを受け持つ経路を返す。同時に包めるのは 1 本だけ。
    /// 破棄するときは、作成中のレポートを書き終えるまで待つ。
    /// @param ui UI 側の経路。戻り値より長く生存させる
    /// @return 包んだ経路。中継か UiBridge の UI 側に使う。このオブジェクトより先に破棄する
    [[nodiscard]] std::unique_ptr<control_protocol::MessageChannel> attach(
        control_protocol::MessageChannel& ui);

    /// エンジンとの接続が切れた（親機モード）。レポートにつながっていないことを書く。
    void on_engine_detached();

private:
    class Attachment;
    class TickTimer;

    [[nodiscard]] std::optional<std::filesystem::path> make_report(
        const std::vector<std::string>& session_lines) const;

    std::filesystem::path data_dir_;
    std::string mode_label_;
    common::Logger& logger_;
    // 包んでいる経路の受け持ち。attach() の戻り値が破棄されると nullptr に戻る。
    DiagnosticsGate* gate_ = nullptr;
    std::unique_ptr<TickTimer> timer_;
};

}  // namespace vocroz::pa_desktop
