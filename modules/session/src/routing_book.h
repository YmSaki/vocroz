// SPDX-License-Identifier: AGPL-3.0-only
//
// ルーティングの状態（適用中の構成、ステージング中の構成、バスとセンドのレベル）と、その遷移の規則。
// 構成は「ステージング → 検証 → 承認 → 適用」の順にだけ変わり、ミキサーのグラフを差し替えるのは
// 適用のときだけにする。ミキサーへの反映と UI
// への通知は呼び出し側（HostCommandHandler、HostContext） が行い、ここは状態だけを持つ。
#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/plugin_description.h"

namespace vocroz::session {

/// ルーティングの状態。
/// revision は、適用中かステージング中の構成をコマンドで変えたときと、ストリップの削除で
/// 適用中の構成から参照を取り除いたときに進める。
/// スレッド安全性: コントロールスレッドからだけ使う。
class RoutingBook {
public:
    RoutingBook();

    /// UI に送るルーティング全体の状態。
    [[nodiscard]] const control_protocol::RoutingInfo& info() const noexcept {
        return info_;
    }

    /// 構成をステージングする。検証で問題があっても受け付け、理由を RoutingCheck に残す。
    /// @param config    ステージングする構成
    /// @param strip_ids 今あるチャンネルストリップの entity_id
    void stage(control_protocol::RoutingConfig config, std::span<const std::string> strip_ids);

    /// ステージング中の構成を捨てる。
    /// @return 捨てる構成がなければ INVALID_STATE
    [[nodiscard]] common::Result<void, control_protocol::ErrorCode> discard();

    /// ステージング中の構成を検証し直し、適用してよいかを判断する。状態は変えない
    /// （ステージング中の検証の結果だけは最新にする）。
    /// @param approve_feedback オペレーターがループを承認した
    /// @param strip_ids        今あるチャンネルストリップの entity_id
    /// @return 適用してよければ成功。ステージング中の構成がない、問題がある、承認の要るループを
    ///         承認していない、のいずれかなら INVALID_STATE
    [[nodiscard]] common::Result<void, control_protocol::ErrorCode> prepare_commit(
        bool approve_feedback, std::span<const std::string> strip_ids);

    /// prepare_commit() が成功した構成を適用中にする。新しいバスとセンドのレベルは
    /// ミュートで 0 dB（初期ミュート）、同じ entity_id が残るものは値を引き継ぐ。
    void commit();

    /// 挿入と音源に使えるプラグインの一覧を置き換え、ステージング中の構成を検証し直す。
    /// 適用中の構成は変えない（読み込み済みのプラグインはそのまま使い続ける）。
    /// @param plugins   使えるプラグイン
    /// @param strip_ids 今あるチャンネルストリップの entity_id
    void set_plugins(std::vector<PluginDescription> plugins,
                     std::span<const std::string> strip_ids);

    /// 挿入に使えるプラグインの一覧。
    [[nodiscard]] const std::vector<PluginDescription>& plugins() const noexcept {
        return plugins_;
    }

    /// バスかセンドのレベルを返す。なければ nullptr。
    [[nodiscard]] control_protocol::RouteLevel* find_level(const std::string& entity_id) noexcept;

    /// ストリップの削除を反映する。適用中の構成からそのストリップを参照するセンド、手動ディレイ、
    /// 挿入、子機の MIDI の経路を取り除き、ステージング中の構成は検証し直す（参照が切れたことを UI
    /// に示すため）。
    /// @param strip_id  削除したストリップ
    /// @param strip_ids 削除後に残っているチャンネルストリップの entity_id
    /// @return 適用中の構成が変わり、ミキサーへ適用し直す必要があれば true
    bool forget_strip(const std::string& strip_id, std::span<const std::string> strip_ids);

private:
    control_protocol::RoutingInfo info_;
    std::vector<PluginDescription> plugins_;
};

/// 構成から、チャンネルストリップを参照するセンド、手動ディレイ、挿入、子機の MIDI の経路を
/// 取り除く。ストリップの entity_id
/// はセッションごとに振り直すので、保存して次の起動に持ち越せるのは
/// Master、バス、追加の出力、遅延ノード、音源の間の結線と、Master とバスへの挿入と、MIDI デバイスの
/// 経路だけである。
/// @param config 適用中の構成
/// @return ストリップを参照しない部分だけの構成
[[nodiscard]] control_protocol::RoutingConfig without_strip_references(
    control_protocol::RoutingConfig config);

/// 構成から音源を取り除き、その音源から出るセンドと、その音源への MIDI の経路も取り除く。
/// 起動時に、一覧にないプラグインの音源を外して戻すのに使う。
/// @param config  構成
/// @param removed 取り除く音源の entity_id なら true を返す関数
/// @return 取り除いた構成
[[nodiscard]] control_protocol::RoutingConfig without_instruments(
    control_protocol::RoutingConfig config, const std::function<bool(const std::string&)>& removed);

/// 構成のプラグインの枠（挿入と音源の VSTi）を、読み込みと状態の保存に使う一覧にして返す。
/// 音源は entity_id と target を音源の entity_id にした挿入として表す。読み込み、失敗、エディター、
/// 状態の保存を挿入と同じ仕組みで扱うため（docs/adr/0056-instrument-and-midi-routing.md）。
/// @param config 構成
/// @return 挿入の並び、音源の並びの順の一覧
[[nodiscard]] std::vector<control_protocol::RoutingInsert> plugin_slots(
    const control_protocol::RoutingConfig& config);

/// 構成の MIDI の経路が参照する MIDI デバイスの ID を、重複なく経路の順に返す。
/// 開く MIDI デバイスはこれだけにする（docs/adr/0056-instrument-and-midi-routing.md）。
[[nodiscard]] std::vector<std::string> midi_device_ids(
    const control_protocol::RoutingConfig& config);

}  // namespace vocroz::session
