// SPDX-License-Identifier: AGPL-3.0-only
// フェイクエンジンの診断レポートの作成。remote-pa の DiagnosticsGate を簡略化して、作成中（CREATING）を
// 経て通知を送ることと、作成中の拒否を再現する。
// 規則の正本は C++ 側（apps/pa-desktop/src/diagnostics_gate.cpp、
// docs/adr/0061-diagnostic-report-from-ui.md）で、ここは画面の開発と手動の確認のための写しである。
// ブラウザではファイルを書けないので、時間を置いて作れたことにするだけにする。

import type { DiagnosticsInfo, DiscreteCommand, EngineToUiMessage, ErrorCode } from "../messages";
import type { Timers } from "../../utils/timers";

/** 診断レポートの entity の ID。 */
export const kDiagnosticsId = "diagnostics";
/** 作成にかかる時間（ms）。画面で「作成中」を目で追える長さにする。 */
export const kFakeDiagnosticsMs = 1200;

/** 診断レポートのコマンド。 */
export type DiagnosticsCommand = Extract<DiscreteCommand, { type: "create_diagnostic_report" }>;

/** コマンドの適用の結果。 */
export type DiagnosticsChange = { ok: true; revision: number } | { ok: false; error: ErrorCode };

/** フェイクエンジンの診断レポート。 */
export class FakeDiagnostics {
  private state: DiagnosticsInfo = { entity_id: kDiagnosticsId, revision: 0, state: "IDLE" };

  /**
   * @param timers 作成の終わりを遅らせるタイマー
   * @param emit 作り終えたときに状態と通知を UI へ送る
   */
  constructor(
    private readonly timers: Timers,
    private readonly emit: (message: EngineToUiMessage) => void,
  ) {}

  /** 今の状態。 */
  info(): DiagnosticsInfo {
    return this.state;
  }

  /**
   * 診断レポートのコマンドを適用する。
   * @param command 診断レポートのコマンド
   */
  apply(command: DiagnosticsCommand): DiagnosticsChange {
    if (command.entity_id !== kDiagnosticsId) return { ok: false, error: "NOT_FOUND" };
    if (command.expected_revision !== this.state.revision) {
      return { ok: false, error: "REVISION_CONFLICT" };
    }
    if (this.state.state !== "IDLE") return { ok: false, error: "INVALID_STATE" };
    this.update("CREATING");
    this.timers.setTimeout(() => this.finish(), kFakeDiagnosticsMs);
    return { ok: true, revision: this.state.revision };
  }

  private finish(): void {
    this.update("IDLE");
    this.emit({ type: "diagnostics_updated", diagnostics: this.state });
    this.emit({ type: "notice", severity: "info", code: "diagnostic_report_created", params: {} });
  }

  private update(state: DiagnosticsInfo["state"]): void {
    this.state = { ...this.state, state, revision: this.state.revision + 1 };
  }
}
