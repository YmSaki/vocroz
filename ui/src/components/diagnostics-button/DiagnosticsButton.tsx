// SPDX-License-Identifier: AGPL-3.0-only
// 診断レポートを作るボタン（Presentational）。親機のツールバーと子機の画面で使う。
// 「作成中」の表示は ACK のあとに届く状態（DiagnosticsInfo）で切り替える（エンジン主権と同じ規則）。

import { t } from "../../i18n/i18n";
import type { DiagnosticsInfo } from "../../ipc/messages";

/** 診断レポートのボタンの props。 */
export interface DiagnosticsButtonProps {
  /** 診断レポートの状態。まだ届いていなければ null（押せない）。 */
  diagnostics: DiagnosticsInfo | null;
  /** コマンドの ACK を待っているか。 */
  pending: boolean;
  /** 診断レポートを作る。 */
  onCreate: () => void;
  /** ボタンの class（置く場所の見た目に合わせる）。 */
  className: string;
}

/** 診断レポートを作るボタン。 */
export function DiagnosticsButton({
  diagnostics,
  pending,
  onCreate,
  className,
}: DiagnosticsButtonProps) {
  const creating = diagnostics?.state === "CREATING";
  return (
    <button
      type="button"
      class={className}
      title={t("diagnostics.hint")}
      disabled={diagnostics === null || pending || creating}
      onClick={onCreate}
    >
      {creating ? t("diagnostics.creating") : t("diagnostics.create")}
    </button>
  );
}
