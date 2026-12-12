// SPDX-License-Identifier: AGPL-3.0-only
// ルーティングの構成のうち、プラグインの挿入の編集欄。
// 挿入はほかの構成と同じくステージングして「適用」で反映する（docs/adr/0042-plugin-insert.md）。
// 読み込みの状態とエディターはエンジンが適用中の挿入にだけ持つので、適用前の挿入には出さない。
// 失敗した挿入の読み込み直しと、プラグインの信頼済み（インプロセス）の切り替えは、ステージングを
// 通さずにエンジンへ直接送る（docs/adr/0063-plugin-out-of-process.md）。

import { useState } from "preact/hooks";
import { t } from "../../i18n/i18n";
import type {
  PluginEntry,
  PluginInsertStatus,
  RoutingCheck,
  RoutingConfig,
} from "../../ipc/messages";
import { PluginRunControls } from "./PluginRunControls";
import { pluginLabel, pluginStatusText } from "./plugin-status";
import type { NodeOption } from "./RoutingEditor";
import {
  addInsert,
  kRoutingIdPrefix,
  removeInsert,
  rowClassOf,
  updateInsertPlugin,
} from "./routing-edit";

/** 挿入の編集欄の props。 */
export interface InsertsSectionProps {
  config: RoutingConfig;
  /** 挿す先にできるノード（ストリップ、バス、Master）。 */
  targets: readonly NodeOption[];
  /** 挿せるプラグイン（VSTi を除いた一覧）。 */
  plugins: readonly PluginEntry[];
  /** 挿入の読み込みの状態。適用していない挿入は undefined。 */
  statusOf: (insertId: string) => PluginInsertStatus | undefined;
  /** ステージング中の構成の検証の結果。適用中の構成を出しているときは null。 */
  check: RoutingCheck | null;
  labelOf: (entityId: string) => string;
  newId: (prefix: string) => string;
  disabled: boolean;
  onChange: (config: RoutingConfig) => void;
  onOpenEditor: (insertId: string) => void;
  /** プラグインのコマンド（読み込み直し、信頼済みの切り替え）を送れないなら true。 */
  pluginDisabled: boolean;
  /** 失敗した挿入を読み込み直す。 */
  onReload: (insertId: string) => void;
  /** プラグインを信頼済み（インプロセス）にするか、やめる。 */
  onSetTrusted: (pluginId: string, trusted: boolean) => void;
}

/** プラグインの挿入の編集欄。 */
export function InsertsSection({
  config,
  targets,
  plugins,
  statusOf,
  check,
  labelOf,
  newId,
  disabled,
  onChange,
  onOpenEditor,
  pluginDisabled,
  onReload,
  onSetTrusted,
}: InsertsSectionProps) {
  const [target, setTarget] = useState<string>("master");
  const first = plugins[0];
  // 選んでいた挿す先がなくなったら（バスを消したなど）、Master に戻す。
  const selectedTarget = targets.some((n) => n.entityId === target) ? target : "master";

  return (
    <section class="routing-section" aria-label={t("routing.inserts")}>
      <header class="routing-section__header">
        <h2>{t("routing.inserts")}</h2>
        <div class="routing-section__actions">
          <select
            value={selectedTarget}
            disabled={disabled}
            aria-label={t("routing.insert_target_label")}
            onChange={(e) => setTarget(e.currentTarget.value)}
          >
            {targets.map((n) => (
              <option key={n.entityId} value={n.entityId}>
                {n.label}
              </option>
            ))}
          </select>
          <button
            type="button"
            disabled={disabled || first === undefined}
            onClick={() => {
              if (first === undefined) return;
              onChange(
                addInsert(config, {
                  entity_id: newId(kRoutingIdPrefix.insert),
                  target: selectedTarget,
                  plugin_id: first.plugin_id,
                }),
              );
            }}
          >
            {t("routing.add_insert")}
          </button>
        </div>
      </header>
      <p class="routing-section__hint">
        {first === undefined ? t("routing.insert_no_plugins") : t("routing.insert_hint")}
      </p>
      {config.inserts.map((insert) => {
        const status = statusOf(insert.entity_id);
        const known = plugins.some((p) => p.plugin_id === insert.plugin_id);
        const name = pluginLabel(plugins, insert.plugin_id);
        return (
          <div
            key={insert.entity_id}
            class={rowClassOf(check, insert.entity_id)}
            data-entity-id={insert.entity_id}
          >
            <span class="routing-row__mark">
              {status?.state === "FAILED" || check?.issue_entity_id === insert.entity_id ? "!" : ""}
            </span>
            <span class="routing-row__name">{labelOf(insert.target)}</span>
            <select
              value={insert.plugin_id}
              disabled={disabled}
              aria-label={t("routing.insert_plugin_label", { name: labelOf(insert.target) })}
              onChange={(e) =>
                onChange(updateInsertPlugin(config, insert.entity_id, e.currentTarget.value))
              }
            >
              {known ? null : <option value={insert.plugin_id}>{insert.plugin_id}</option>}
              {plugins.map((p) => (
                <option key={p.plugin_id} value={p.plugin_id}>
                  {p.name}
                </option>
              ))}
            </select>
            <span
              class={`routing-row__state${status?.state === "FAILED" ? " routing-row__state--failed" : ""}`}
            >
              {pluginStatusText(status)}
            </span>
            <button
              type="button"
              disabled={status?.state !== "READY"}
              aria-label={t("routing.open_editor_label", { name })}
              onClick={() => onOpenEditor(insert.entity_id)}
            >
              {t("routing.open_editor")}
            </button>
            <PluginRunControls
              status={status}
              name={name}
              disabled={pluginDisabled}
              onReload={() => onReload(insert.entity_id)}
              onSetTrusted={(trusted) => onSetTrusted(insert.plugin_id, trusted)}
            />
            <button
              type="button"
              class="routing-row__remove"
              disabled={disabled}
              aria-label={t("routing.remove_label", { name })}
              onClick={() => onChange(removeInsert(config, insert.entity_id))}
            >
              {t("routing.remove")}
            </button>
          </div>
        );
      })}
    </section>
  );
}
