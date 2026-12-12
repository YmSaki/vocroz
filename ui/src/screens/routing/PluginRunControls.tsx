// SPDX-License-Identifier: AGPL-3.0-only
// 挿入と音源で共通の、プラグインの動かし方の操作。失敗したプラグインの読み込み直しと、
// プラグインを信頼済み（インプロセス）にするかの切り替え（docs/adr/0063-plugin-out-of-process.md）。
// どちらもエンジンが適用中の挿入にだけ持つ状態なので、適用前の挿入（status が undefined）には出さない。

import { t } from "../../i18n/i18n";
import type { PluginInsertStatus } from "../../ipc/messages";

/** プラグインの動かし方の操作の props。 */
export interface PluginRunControlsProps {
  /** 挿入か音源の読み込みの状態。適用していなければ undefined。 */
  status: PluginInsertStatus | undefined;
  /** プラグインの表示名。 */
  name: string;
  disabled: boolean;
  onReload: () => void;
  onSetTrusted: (trusted: boolean) => void;
}

/** 失敗したら「読み込み直す」、適用中なら「信頼済み（インプロセス）」の切り替えを出す。 */
export function PluginRunControls({
  status,
  name,
  disabled,
  onReload,
  onSetTrusted,
}: PluginRunControlsProps) {
  if (status === undefined) return null;
  return (
    <>
      {status.state === "FAILED" ? (
        <button
          type="button"
          disabled={disabled}
          aria-label={t("routing.reload_insert_label", { name })}
          onClick={onReload}
        >
          {t("routing.reload_insert")}
        </button>
      ) : null}
      <label class="routing-row__trusted" title={t("routing.trusted_hint")}>
        <input
          type="checkbox"
          checked={status.trusted}
          disabled={disabled}
          aria-label={t("routing.trusted_label", { name })}
          onChange={(e) => onSetTrusted(e.currentTarget.checked)}
        />
        {t("routing.trusted")}
      </label>
    </>
  );
}
