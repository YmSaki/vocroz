// SPDX-License-Identifier: AGPL-3.0-only
// 更新の表示と操作（Presentational）。親機のステータス帯と子機のヘッダーで使う。
// 更新があれば「更新して再起動」、なければ「更新を確認」を出す。表示は届いた状態（UpdateInfo）だけで決め、
// 押したあとの「確認中」「更新しています」も ACK のあとに届く状態で切り替える（エンジン主権と同じ規則）。

import { t } from "../../i18n/i18n";
import type { UpdateInfo } from "../../ipc/messages";
import "./UpdateControl.css";

/** 更新の表示と操作の props。 */
export interface UpdateControlProps {
  /** 更新の状態。まだ届いていなければ null（何も表示しない）。 */
  update: UpdateInfo | null;
  /** 更新のコマンドの ACK を待っているか。 */
  pending: boolean;
  /** 更新を確認する。 */
  onCheck: () => void;
  /** 更新を適用して再起動する。 */
  onApply: () => void;
}

/** 更新の表示と操作。 */
export function UpdateControl({ update, pending, onCheck, onApply }: UpdateControlProps) {
  if (update === null) return null;
  if (update.state === "APPLYING") {
    return (
      <span class="update-control__status" role="status">
        {t("update.applying")}
      </span>
    );
  }
  const busy = pending || update.state === "CHECKING";
  if (update.available_version !== null) {
    return (
      <button
        type="button"
        class="update-control__button update-control__button--available"
        title={t("status.update_available", { version: update.available_version })}
        disabled={busy}
        onClick={onApply}
      >
        {t("update.apply")}
      </button>
    );
  }
  return (
    <button type="button" class="update-control__button" disabled={busy} onClick={onCheck}>
      {update.state === "CHECKING" ? t("update.checking") : t("update.check")}
    </button>
  );
}
