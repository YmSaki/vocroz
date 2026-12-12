// SPDX-License-Identifier: AGPL-3.0-only
// ルーティングの構成のうち、音源（VSTi）の編集欄。
// 音源はほかの構成と同じくステージングして「適用」で反映する。VSTi の音は音源の段（フェーダーとミュート）
// を通って、Master かバスへ流れる。新しい音源の段はミュートで始まる（docs/adr/0056-instrument-and-midi-routing.md）。
// 読み込みの状態とエディターはエンジンが適用中の音源にだけ持つので、適用前の音源には出さない。
// 失敗した音源の読み込み直しと、プラグインの信頼済み（インプロセス）の切り替えは、ステージングを
// 通さずにエンジンへ直接送る（docs/adr/0063-plugin-out-of-process.md）。

import type { JSX } from "preact";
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
  addInstrument,
  kRoutingIdPrefix,
  removeInstrument,
  rowClassOf,
  updateInstrument,
} from "./routing-edit";

/** 音源の編集欄の props。 */
export interface InstrumentsSectionProps {
  config: RoutingConfig;
  /** 流す先にできるノード（Master、バス）。 */
  targets: readonly NodeOption[];
  /** 選べる VSTi（プラグインの一覧のうち音源のもの）。 */
  plugins: readonly PluginEntry[];
  /** 音源の読み込みの状態。適用していない音源は undefined。 */
  statusOf: (instrumentId: string) => PluginInsertStatus | undefined;
  /** ステージング中の構成の検証の結果。適用中の構成を出しているときは null。 */
  check: RoutingCheck | null;
  labelOf: (entityId: string) => string;
  newId: (prefix: string) => string;
  disabled: boolean;
  onChange: (config: RoutingConfig) => void;
  onOpenEditor: (instrumentId: string) => void;
  /** プラグインのコマンド（読み込み直し、信頼済みの切り替え）を送れないなら true。 */
  pluginDisabled: boolean;
  /** 失敗した音源を読み込み直す。 */
  onReload: (instrumentId: string) => void;
  /** プラグインを信頼済み（インプロセス）にするか、やめる。 */
  onSetTrusted: (pluginId: string, trusted: boolean) => void;
}

function inputValue(event: JSX.TargetedEvent<HTMLInputElement | HTMLSelectElement>): string {
  return event.currentTarget.value;
}

/** 音源の編集欄。 */
export function InstrumentsSection({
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
}: InstrumentsSectionProps) {
  const first = plugins[0];

  return (
    <section class="routing-section" aria-label={t("routing.instruments")}>
      <header class="routing-section__header">
        <h2>{t("routing.instruments")}</h2>
        <button
          type="button"
          disabled={disabled || first === undefined}
          onClick={() => {
            if (first === undefined) return;
            onChange(
              addInstrument(config, {
                entity_id: newId(kRoutingIdPrefix.instrument),
                name: t("routing.default_instrument_name", { n: config.instruments.length + 1 }),
                plugin_id: first.plugin_id,
                target: "master",
              }),
            );
          }}
        >
          {t("routing.add_instrument")}
        </button>
      </header>
      <p class="routing-section__hint">
        {first === undefined ? t("routing.instrument_no_plugins") : t("routing.instrument_hint")}
      </p>
      {config.instruments.map((instrument) => {
        const id = instrument.entity_id;
        const status = statusOf(id);
        const known = plugins.some((p) => p.plugin_id === instrument.plugin_id);
        const knownTarget = targets.some((n) => n.entityId === instrument.target);
        const name = labelOf(id);
        return (
          <div key={id} class={rowClassOf(check, id)} data-entity-id={id}>
            <span class="routing-row__mark">
              {status?.state === "FAILED" || check?.issue_entity_id === id ? "!" : ""}
            </span>
            <input
              type="text"
              value={instrument.name}
              disabled={disabled}
              aria-label={t("routing.name_label", { name })}
              onChange={(e) => onChange(updateInstrument(config, id, { name: inputValue(e) }))}
            />
            <select
              value={instrument.plugin_id}
              disabled={disabled}
              aria-label={t("routing.instrument_plugin_label", { name })}
              onChange={(e) => onChange(updateInstrument(config, id, { plugin_id: inputValue(e) }))}
            >
              {known ? null : (
                <option value={instrument.plugin_id}>
                  {pluginLabel(plugins, instrument.plugin_id)}
                </option>
              )}
              {plugins.map((p) => (
                <option key={p.plugin_id} value={p.plugin_id}>
                  {p.name}
                </option>
              ))}
            </select>
            <span class="routing-row__arrow" aria-hidden="true">
              →
            </span>
            <select
              value={instrument.target}
              disabled={disabled}
              aria-label={t("routing.instrument_target_label", { name })}
              onChange={(e) => onChange(updateInstrument(config, id, { target: inputValue(e) }))}
            >
              {knownTarget ? null : (
                <option value={instrument.target}>{labelOf(instrument.target)}</option>
              )}
              {targets.map((n) => (
                <option key={n.entityId} value={n.entityId}>
                  {n.label}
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
              onClick={() => onOpenEditor(id)}
            >
              {t("routing.open_editor")}
            </button>
            <PluginRunControls
              status={status}
              name={name}
              disabled={pluginDisabled}
              onReload={() => onReload(id)}
              onSetTrusted={(trusted) => onSetTrusted(instrument.plugin_id, trusted)}
            />
            <button
              type="button"
              class="routing-row__remove"
              disabled={disabled}
              aria-label={t("routing.remove_label", { name })}
              onClick={() => onChange(removeInstrument(config, id))}
            >
              {t("routing.remove")}
            </button>
          </div>
        );
      })}
    </section>
  );
}
