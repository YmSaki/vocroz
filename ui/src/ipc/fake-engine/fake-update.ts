// SPDX-License-Identifier: AGPL-3.0-only
// フェイクエンジンの更新の確認と適用。remote-pa の UpdateGate と update の UpdateMonitor を簡略化して、
// 確認（CHECKING を経て結果）と、セッション中の適用の拒否を再現する。
// 規則の正本は C++ 側（modules/update/src/update_monitor.cpp、apps/pa-desktop/src/update_gate.cpp、
// docs/adr/0013-installer-and-updater.md）で、ここは画面の開発と手動の確認のための写しである。
// ブラウザでは再起動できないので、適用は APPLYING のまま止める。

import type {
  DiscreteCommand,
  EngineToUiMessage,
  ErrorCode,
  UpdateCheckResult,
  UpdateInfo,
} from "../messages";
import type { Timers } from "../../utils/timers";

/** 更新の entity の ID。 */
export const kUpdateId = "update";
/** 確認にかかる時間（ms）。画面で「確認中」を目で追える長さにする。 */
export const kFakeUpdateCheckMs = 1500;

/** 更新のコマンド。 */
export type UpdateCommand = Extract<DiscreteCommand, { type: "check_update" | "apply_update" }>;

/** コマンドの適用の結果。 */
export type UpdateChange = { ok: true; revision: number } | { ok: false; error: ErrorCode };

/** 次の確認の結果（開発時にブラウザのコンソールから変える）。 */
export interface FakeCheckOutcome {
  result: UpdateCheckResult;
  /** AVAILABLE のときの版。 */
  version?: string;
}

/** フェイクエンジンの更新。 */
export class FakeUpdate {
  private state: UpdateInfo;
  private next: FakeCheckOutcome;

  /**
   * @param timers 確認の終わりを遅らせるタイマー
   * @param emit 確認が終わったときに状態と通知を UI へ送る
   * @param available 起動時に見つかっている更新の版。なければ null
   */
  constructor(
    private readonly timers: Timers,
    private readonly emit: (message: EngineToUiMessage) => void,
    available: string | null,
  ) {
    this.state = {
      entity_id: kUpdateId,
      revision: 1,
      state: "IDLE",
      available_version: available,
      last_check: available === null ? null : "AVAILABLE",
    };
    this.next =
      available === null ? { result: "UP_TO_DATE" } : { result: "AVAILABLE", version: available };
  }

  /** 今の状態。 */
  info(): UpdateInfo {
    return this.state;
  }

  /** 次の確認の結果を決める。 */
  setNextCheck(outcome: FakeCheckOutcome): void {
    this.next = outcome;
  }

  /**
   * 更新のコマンドを適用する。
   * @param command 更新のコマンド
   * @param sessionBusy セッションの稼働中（親機はセッションあり、子機は接続中）か
   */
  apply(command: UpdateCommand, sessionBusy: boolean): UpdateChange {
    if (command.entity_id !== kUpdateId) return { ok: false, error: "NOT_FOUND" };
    if (command.expected_revision !== this.state.revision) {
      return { ok: false, error: "REVISION_CONFLICT" };
    }
    if (this.state.state !== "IDLE") return { ok: false, error: "INVALID_STATE" };
    switch (command.type) {
      case "check_update":
        this.update({ state: "CHECKING" });
        this.timers.setTimeout(() => this.finishCheck(), kFakeUpdateCheckMs);
        return { ok: true, revision: this.state.revision };
      case "apply_update":
        if (this.state.available_version === null || sessionBusy) {
          return { ok: false, error: "INVALID_STATE" };
        }
        this.update({ state: "APPLYING" });
        return { ok: true, revision: this.state.revision };
    }
  }

  private finishCheck(): void {
    const { result, version } = this.next;
    const before = this.state.available_version;
    const available =
      result === "AVAILABLE" ? (version ?? null) : result === "FAILED" ? before : null;
    this.update({ state: "IDLE", last_check: result, available_version: available });
    this.emit({ type: "update_updated", update: this.state });
    // フェイクの確認はいつも利用者の操作で始まるので、結果をすべて知らせる。
    if (result === "AVAILABLE" && available !== null) {
      this.emit({
        type: "notice",
        severity: "info",
        code: "update_available",
        params: { version: available },
      });
    } else if (result === "UP_TO_DATE") {
      this.emit({ type: "notice", severity: "info", code: "update_up_to_date", params: {} });
    } else {
      this.emit({ type: "notice", severity: "warning", code: "update_check_failed", params: {} });
    }
  }

  private update(patch: Partial<UpdateInfo>): void {
    this.state = { ...this.state, ...patch, revision: this.state.revision + 1 };
  }
}
