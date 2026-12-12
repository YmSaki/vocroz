// SPDX-License-Identifier: AGPL-3.0-only
// ルーティングの構成のうち、MIDI の経路の編集欄と Panic のボタン。
// 送り元は親機につないだ MIDI デバイスか子機のストリップ、送り先は音源。エンジンは適用中の経路が参照する
// MIDI デバイスだけを開く（docs/adr/0056-instrument-and-midi-routing.md）。
// Panic は構成を変えず、すぐにすべての MIDI の入力の発音中のノートを止める。

import { t } from "../../i18n/i18n";
import type {
  MidiDevice,
  MidiSourceKind,
  RoutingCheck,
  RoutingConfig,
  RoutingMidiRoute,
} from "../../ipc/messages";
import type { NodeOption } from "./RoutingEditor";
import {
  addMidiRoute,
  kRoutingIdPrefix,
  removeMidiRoute,
  rowClassOf,
  updateMidiRoute,
} from "./routing-edit";

/** MIDI の経路の編集欄の props。 */
export interface MidiRoutesSectionProps {
  config: RoutingConfig;
  /** 親機につながっている MIDI 入力ポート。 */
  devices: readonly MidiDevice[];
  /** 子機の MIDI を送り元にできるストリップ。 */
  strips: readonly NodeOption[];
  /** ステージング中の構成の検証の結果。適用中の構成を出しているときは null。 */
  check: RoutingCheck | null;
  labelOf: (entityId: string) => string;
  /** 経路の送り元の表示名。 */
  sourceLabelOf: (kind: MidiSourceKind, sourceId: string) => string;
  newId: (prefix: string) => string;
  disabled: boolean;
  /** Panic を送っている間は true。 */
  panicPending: boolean;
  onChange: (config: RoutingConfig) => void;
  onPanic: () => void;
}

/** 送り元の選択肢の値。種類と ID を 1 つの文字列にする（ID に区切りの文字が含まれても先頭で分ける）。 */
function sourceValue(kind: MidiSourceKind, sourceId: string): string {
  return `${kind}:${sourceId}`;
}

function parseSource(value: string): Pick<RoutingMidiRoute, "source_kind" | "source_id"> {
  const separator = value.indexOf(":");
  const kind = value.slice(0, separator);
  return {
    source_kind: kind === "STRIP" ? "STRIP" : "DEVICE",
    source_id: value.slice(separator + 1),
  };
}

/** MIDI の経路の編集欄。 */
export function MidiRoutesSection({
  config,
  devices,
  strips,
  check,
  labelOf,
  sourceLabelOf,
  newId,
  disabled,
  panicPending,
  onChange,
  onPanic,
}: MidiRoutesSectionProps) {
  const sources = [
    ...devices.map((d) => ({ kind: "DEVICE" as const, id: d.id })),
    ...strips.map((s) => ({ kind: "STRIP" as const, id: s.entityId })),
  ];
  const instruments = config.instruments.map((i) => i.entity_id);
  // 新しい経路は、まだつないでいない送り元と音源の組のうち最初のものにする。同じ組を重ねると、
  // 適用できない構成をいきなり作ってしまうため。
  const defaultRoute = () => {
    for (const instrument of instruments) {
      for (const source of sources) {
        const used = config.midi_routes.some(
          (r) =>
            r.instrument === instrument &&
            r.source_kind === source.kind &&
            r.source_id === source.id,
        );
        if (!used) return { source, instrument };
      }
    }
    return null;
  };
  const next = defaultRoute();

  return (
    <section class="routing-section" aria-label={t("routing.midi_routes")}>
      <header class="routing-section__header">
        <h2>{t("routing.midi_routes")}</h2>
        <div class="routing-section__actions">
          <button
            type="button"
            disabled={disabled || next === null}
            onClick={() => {
              if (next === null) return;
              onChange(
                addMidiRoute(config, {
                  entity_id: newId(kRoutingIdPrefix.midiRoute),
                  source_kind: next.source.kind,
                  source_id: next.source.id,
                  instrument: next.instrument,
                }),
              );
            }}
          >
            {t("routing.add_midi_route")}
          </button>
          <button type="button" class="midi-panic" disabled={panicPending} onClick={onPanic}>
            {t("midi.panic")}
          </button>
        </div>
      </header>
      <p class="routing-section__hint">
        {instruments.length === 0
          ? t("routing.midi_route_no_instruments")
          : sources.length === 0
            ? t("routing.midi_route_no_sources")
            : t("routing.midi_route_hint")}
      </p>
      {config.midi_routes.map((route) => {
        const id = route.entity_id;
        const value = sourceValue(route.source_kind, route.source_id);
        const knownSource = sources.some((s) => sourceValue(s.kind, s.id) === value);
        const knownInstrument = instruments.includes(route.instrument);
        const name = labelOf(id);
        return (
          <div key={id} class={rowClassOf(check, id)} data-entity-id={id}>
            <span class="routing-row__mark">{check?.issue_entity_id === id ? "!" : ""}</span>
            <select
              value={value}
              disabled={disabled}
              aria-label={t("routing.midi_source_label", { name })}
              onChange={(e) =>
                onChange(updateMidiRoute(config, id, parseSource(e.currentTarget.value)))
              }
            >
              {knownSource ? null : (
                <option value={value}>{sourceLabelOf(route.source_kind, route.source_id)}</option>
              )}
              {sources.map((s) => (
                <option key={sourceValue(s.kind, s.id)} value={sourceValue(s.kind, s.id)}>
                  {sourceLabelOf(s.kind, s.id)}
                </option>
              ))}
            </select>
            <span class="routing-row__arrow" aria-hidden="true">
              →
            </span>
            <select
              value={route.instrument}
              disabled={disabled}
              aria-label={t("routing.midi_instrument_label", { name })}
              onChange={(e) =>
                onChange(updateMidiRoute(config, id, { instrument: e.currentTarget.value }))
              }
            >
              {knownInstrument ? null : (
                <option value={route.instrument}>{labelOf(route.instrument)}</option>
              )}
              {instruments.map((instrument) => (
                <option key={instrument} value={instrument}>
                  {labelOf(instrument)}
                </option>
              ))}
            </select>
            <button
              type="button"
              class="routing-row__remove"
              disabled={disabled}
              aria-label={t("routing.remove_label", { name })}
              onClick={() => onChange(removeMidiRoute(config, id))}
            >
              {t("routing.remove")}
            </button>
          </div>
        );
      })}
    </section>
  );
}
