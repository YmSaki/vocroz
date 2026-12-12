// SPDX-License-Identifier: AGPL-3.0-only
//
// 挿入ごとのプラグインの読み込みの状態（読み込み中、使える、失敗）と、グラフに渡す処理と失敗の印。
// 適用中のルーティングの挿入に合わせて、読み込みと破棄を PluginRack に依頼する。
// ミキサーへの反映と UI への通知は呼び出し側（HostContext）が行い、ここは状態だけを持つ
// （docs/adr/0042-plugin-insert.md）。
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "vocroz/audio_core/plugin_fault.h"
#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/common/result.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/session/plugin_description.h"
#include "vocroz/session/ports/mixer_control.h"
#include "vocroz/session/ports/plugin_loader.h"
#include "vocroz/session/ports/plugin_rack.h"
#include "vocroz/session/settings.h"

namespace vocroz::session {

/// 挿入の読み込みの状態。
enum class InsertLoadState {
    kLoading,  ///< 読み込みを依頼して、結果を待っている
    kReady,    ///< 読み込みが済み、グラフで使っている
    /// 読み込みか処理に失敗した。経路は無音のままにし、読み込み直すか、挿入を外して挿し直すまで
    /// 戻さない
    kFailed,
};

/// 挿入が失敗した理由。
enum class InsertFailure {
    kNotFound,           ///< プラグインが見つからない
    kInstantiateFailed,  ///< インスタンスを作れなかった
    kUnsupportedLayout,  ///< チャンネル構成が合わない
    kProcessingFailed,   ///< 処理中に失敗した（PluginFault）
    /// アウトオブプロセスのホストが終わった（読み込み中か処理中にプラグインが落ちた）
    /// （docs/adr/0063-plugin-out-of-process.md）
    kHostLost,
    /// アウトオブプロセスのホストが応答しない（読み込み中か処理中にプラグインが止まった）
    kNotResponding,
};

/// 挿入 1 つの状態。
struct InsertSlot {
    std::string plugin_id;
    PluginLoadTicket ticket = 0;
    InsertLoadState state = InsertLoadState::kLoading;
    std::optional<InsertFailure> failure;
    std::shared_ptr<audio_core::PluginProcessor> processor;
    std::shared_ptr<audio_core::PluginFault> fault;
};

/// 読み込みの結果。
using PluginLoadResult =
    common::Result<std::shared_ptr<audio_core::PluginProcessor>, PluginLoadError>;

/// 挿入ごとの読み込みの状態。
/// スレッド安全性: コントロールスレッドからだけ使う。
class PluginInsertBook {
public:
    /// @param rack 読み込みと破棄の依頼先。このオブジェクトより長く生きること
    explicit PluginInsertBook(PluginRack& rack);

    /// 適用中の構成の挿入に合わせる。新しい挿入と、プラグインを替えた挿入は読み込みを依頼し、
    /// なくなった挿入とプラグインを替えた挿入の前のインスタンスは破棄を依頼する。
    /// 構成を適用してから呼ぶ。グラフが前の処理を手放してから破棄されるようにするため。
    /// 読み込む挿入に保存した状態があれば（entity_id
    /// とプラグインが同じもの）、読み込みと一緒に渡す。
    /// @param inserts 適用中の構成の挿入
    /// @param plugins 使えるプラグインの一覧。一覧にないプラグインの挿入は kNotFound で失敗にする
    /// @param saved   保存してあるプラグインの状態
    /// @param trusted 信頼済み（インプロセスで動かす）プラグインの識別子。それ以外はアウトオブ
    ///                プロセスで読み込む（docs/adr/0063-plugin-out-of-process.md）
    void reconcile(std::span<const control_protocol::RoutingInsert> inserts,
                   std::span<const PluginDescription> plugins,
                   std::span<const SavedPluginState> saved = {},
                   std::span<const std::string> trusted = {});

    /// 挿入のプラグインを、挿し直さずに新しいインスタンスで読み込み直すよう依頼する。挿入は
    /// 読み込み中になり、済むまでその経路は無音になる。今のインスタンスから状態を取れなければ、
    /// 保存してある状態を戻す（PluginRack::reload()）。プラグインが一覧にもうなければ、今の
    /// インスタンスを手放して kNotFound で失敗にする。
    /// @param insert_id 挿入の entity_id
    /// @param plugins   使えるプラグインの一覧
    /// @param saved     保存してあるプラグインの状態
    /// @param trusted   信頼済みのプラグインの識別子
    /// @return 挿入がなければ false
    bool reload(const std::string& insert_id, std::span<const PluginDescription> plugins,
                std::span<const SavedPluginState> saved, std::span<const std::string> trusted);

    /// プラグインを使っているすべての挿入を読み込み直す。信頼を変えたプラグインを、新しい実行の
    /// 場所で動かし直すのに使う。
    /// @param plugin_id プラグインの識別子
    /// @param plugins   使えるプラグインの一覧
    /// @param saved     保存してあるプラグインの状態
    /// @param trusted   信頼済みのプラグインの識別子（変えた後のもの）
    /// @return 読み込み直した挿入の entity_id
    std::vector<std::string> reload_plugin(const std::string& plugin_id,
                                           std::span<const PluginDescription> plugins,
                                           std::span<const SavedPluginState> saved,
                                           std::span<const std::string> trusted);

    /// 読み込みの結果を受け取る。今の依頼の結果でなければ（外したか挿し直した挿入の、遅れて
    /// 届いた結果）捨てる。
    /// @return 今の依頼の結果を反映したら true。読み込みが済んだらグラフを作り直す
    bool on_loaded(const std::string& insert_id, PluginLoadTicket ticket, PluginLoadResult result);

    /// 処理中に失敗した挿入を kFailed にする。グラフは失敗の印で既に無音にしているので、
    /// ここでは状態だけを変える。
    /// @return 新しく失敗にした挿入の entity_id
    std::vector<std::string> collect_faults();

    /// 構成の挿入のうち、読み込みの済んだもの。entity_id とプラグインが構成と同じものだけを返す。
    /// @param inserts グラフにする構成の挿入
    [[nodiscard]] std::vector<InsertedPlugin> ready_for(
        std::span<const control_protocol::RoutingInsert> inserts) const;

    /// 挿入の状態を返す。なければ nullptr。
    [[nodiscard]] const InsertSlot* find(const std::string& insert_id) const;

private:
    // 読み込みか読み込み直しを依頼し、挿入を読み込み中にする。プラグインが一覧になければ
    // kNotFound で失敗にする。
    void request(const std::string& insert_id, InsertSlot& slot,
                 std::span<const PluginDescription> plugins,
                 std::span<const SavedPluginState> saved, std::span<const std::string> trusted,
                 bool reload);

    PluginRack& rack_;
    std::map<std::string, InsertSlot, std::less<>> slots_;
    PluginLoadTicket next_ticket_ = 1;
};

}  // namespace vocroz::session
