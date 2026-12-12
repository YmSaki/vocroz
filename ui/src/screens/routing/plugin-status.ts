// SPDX-License-Identifier: AGPL-3.0-only
// 挿入と音源で共通の、プラグインの読み込みの状態とプラグインの名前の文言。
// どちらも同じ PluginInsertBook の状態なので、表し方を 1 か所にそろえる
// （docs/adr/0056-instrument-and-midi-routing.md）。

import { t, type MessageKey } from "../../i18n/i18n";
import type {
  PluginEntry,
  PluginInsertFailure,
  PluginInsertState,
  PluginInsertStatus,
} from "../../ipc/messages";

const kStateKey: Record<PluginInsertState, MessageKey> = {
  LOADING: "plugin.state.LOADING",
  READY: "plugin.state.READY",
  FAILED: "plugin.state.FAILED",
};

const kFailureKey: Record<PluginInsertFailure, MessageKey> = {
  NOT_FOUND: "plugin.failure.NOT_FOUND",
  INSTANTIATE_FAILED: "plugin.failure.INSTANTIATE_FAILED",
  UNSUPPORTED_LAYOUT: "plugin.failure.UNSUPPORTED_LAYOUT",
  PROCESSING_FAILED: "plugin.failure.PROCESSING_FAILED",
  HOST_LOST: "plugin.failure.HOST_LOST",
  NOT_RESPONDING: "plugin.failure.NOT_RESPONDING",
};

/** 読み込みの状態の文言。適用していなければ「未適用」、失敗したときは理由を出す。 */
export function pluginStatusText(status: PluginInsertStatus | undefined): string {
  if (status === undefined) return t("plugin.state.STAGED");
  if (status.state === "FAILED" && status.failure !== null) return t(kFailureKey[status.failure]);
  return t(kStateKey[status.state]);
}

/** プラグインの表示名。一覧にないプラグインは識別子で示す。 */
export function pluginLabel(plugins: readonly PluginEntry[], pluginId: string): string {
  return plugins.find((p) => p.plugin_id === pluginId)?.name ?? pluginId;
}
