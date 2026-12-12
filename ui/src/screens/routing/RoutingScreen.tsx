// SPDX-License-Identifier: AGPL-3.0-only
// ルーティング画面（Container）。
// 構成の編集はすべてステージングとしてエンジンへ送り、検証の結果とともに戻った構成を表示する。
// 音が変わるのは「適用」を押したときだけで、遅延ノードを通るループは承認の操作がなければ適用しない
// （docs/adr/0026-routing-staging.md）。適用中のバス、音源、センドのフェーダーとミュートは下の段で操作する。
// 音源（VSTi）と MIDI の経路もここで編集し、MIDI の Panic もここから送る
// （docs/adr/0056-instrument-and-midi-routing.md）。

import { useState } from "preact/hooks";
import { kNotificationHistoryWidthPx } from "../../components/toast/NotificationHistory";
import { t, type MessageKey } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import type {
  ChannelStrip,
  DiscreteCommandBody,
  MidiDevice,
  MidiSourceKind,
  RoutingConfig,
  RoutingInfo,
  RoutingIssue,
} from "../../ipc/messages";
import type { EngineLinkStore } from "../../state/engine-link-store";
import type { MixerStore } from "../../state/mixer-store";
import type { OptimisticStore } from "../../state/optimistic-store";
import type { PluginStore } from "../../state/plugin-store";
import type { ToastStore } from "../../state/toast-store";
import { useStore } from "../../state/use-store";
import { EngineWaiting } from "../shared/EngineWaiting";
import { HistorySideBySide } from "../shared/NotificationHistoryLayer";
import { ToastLayer } from "../shared/ToastLayer";
import { useCommand } from "../shared/use-command";
import { useContinuousGain } from "../shared/use-continuous-gain";
import { InsertsSection } from "./InsertsSection";
import { InstrumentsSection } from "./InstrumentsSection";
import { MidiRoutesSection } from "./MidiRoutesSection";
import { PluginScanView } from "./PluginScanView";
import { RouteLevelsView } from "./RouteLevelsView";
import { RoutingEditor, type NodeOption } from "./RoutingEditor";
import { editingConfig, nextRoutingId } from "./routing-edit";
import "./RoutingScreen.css";

/** ルーティング画面の props。依存はコンポジション（main.ts）から注入する。 */
export interface RoutingScreenProps {
  client: EngineClient;
  store: MixerStore;
  /** エンジンとの経路の状態。スナップショットがない間の表示を選ぶ。 */
  engineLink: EngineLinkStore;
  /** プラグインの一覧とスキャンと挿入の状態。 */
  plugins: PluginStore;
  optimistic: OptimisticStore;
  toasts: ToastStore;
  /**
   * 画面を閉じる。同じ窓で開いたときはミキサー画面に戻り、別の窓で開いたときは窓を閉じる。
   */
  onClose: () => void;
  /** 別の窓で開いているか。閉じるボタンの文言を変える。 */
  inOwnWindow?: boolean;
}

/** entity "plugins" に送るコマンド。 */
type PluginCommandBody = Extract<
  DiscreteCommandBody,
  | { type: "rescan_plugins" }
  | { type: "open_plugin_editor" }
  | { type: "midi_panic" }
  | { type: "reload_plugin" }
  | { type: "set_plugin_trusted" }
>;

const kIssueKey: Record<RoutingIssue, MessageKey> = {
  INVALID_ID: "routing.issue.INVALID_ID",
  DUPLICATE_ID: "routing.issue.DUPLICATE_ID",
  TOO_MANY_ITEMS: "routing.issue.TOO_MANY_ITEMS",
  UNKNOWN_NODE: "routing.issue.UNKNOWN_NODE",
  INVALID_SEND: "routing.issue.INVALID_SEND",
  INVALID_SEND_TAP: "routing.issue.INVALID_SEND_TAP",
  DELAY_OUT_OF_RANGE: "routing.issue.DELAY_OUT_OF_RANGE",
  OUTPUT_CHANNEL_OUT_OF_RANGE: "routing.issue.OUTPUT_CHANNEL_OUT_OF_RANGE",
  OVERLAPPING_OUTPUTS: "routing.issue.OVERLAPPING_OUTPUTS",
  UNDELAYED_LOOP: "routing.issue.UNDELAYED_LOOP",
  UNKNOWN_PLUGIN: "routing.issue.UNKNOWN_PLUGIN",
  UNSUPPORTED_PLUGIN: "routing.issue.UNSUPPORTED_PLUGIN",
  INVALID_MIDI_ROUTE: "routing.issue.INVALID_MIDI_ROUTE",
};

/** MIDI の経路の送り元の表示名。つながっていないデバイスは ID で示す。 */
function makeSourceLabelOf(
  devices: readonly MidiDevice[],
  nodeLabel: (entityId: string) => string,
): (kind: MidiSourceKind, sourceId: string) => string {
  return (kind, sourceId) => {
    if (kind === "STRIP") return t("routing.midi_source_strip", { name: nodeLabel(sourceId) });
    const device = devices.find((d) => d.id === sourceId);
    return device !== undefined
      ? device.name || device.id
      : t("routing.midi_device_missing", { id: sourceId });
  };
}

/** ノードの表示名を引く関数を作る。名前のないバスや出力は entity_id で示す。 */
function makeLabelOf(
  config: RoutingConfig,
  applied: RoutingConfig,
  channels: readonly ChannelStrip[],
  devices: readonly MidiDevice[],
  pluginName: (pluginId: string) => string,
): (entityId: string) => string {
  const labels = new Map<string, string>();
  labels.set("master", t("mixer.master"));
  for (const c of channels) labels.set(c.entity_id, c.name || c.short_id);
  // 適用中の構成のあとに編集中の構成を入れ、名前を変えたノードは編集中の名前で示す。
  for (const source of [applied, config]) {
    for (const b of source.buses) labels.set(b.entity_id, b.name || b.entity_id);
    for (const o of source.outputs) labels.set(o.entity_id, o.name || o.entity_id);
    for (const d of source.delays) {
      labels.set(d.entity_id, t("routing.delay_name", { ms: d.delay_ms }));
    }
    // 名前のない音源は VSTi の名前で示す。
    for (const i of source.instruments) {
      labels.set(i.entity_id, i.name || pluginName(i.plugin_id));
    }
  }
  const nodeLabel = (entityId: string) => labels.get(entityId) ?? entityId;
  const sourceLabel = makeSourceLabelOf(devices, nodeLabel);
  for (const source of [applied, config]) {
    for (const s of source.sends) {
      labels.set(s.entity_id, `${nodeLabel(s.from)} → ${nodeLabel(s.to)}`);
    }
    // 挿入は、挿す先とプラグインの名前で示す（検証の問題の箇所を読めるようにするため）。
    for (const i of source.inserts) {
      labels.set(i.entity_id, `${nodeLabel(i.target)} / ${pluginName(i.plugin_id)}`);
    }
    for (const r of source.midi_routes) {
      labels.set(
        r.entity_id,
        `${sourceLabel(r.source_kind, r.source_id)} → ${nodeLabel(r.instrument)}`,
      );
    }
  }
  return nodeLabel;
}

/** 状態の行の文言。 */
function statusText(routing: RoutingInfo, labelOf: (id: string) => string): string {
  const staged = routing.staged;
  if (staged === null) return t("routing.state_applied");
  const { check } = staged;
  if (check.issue !== null) {
    const reason = t(kIssueKey[check.issue]);
    return check.issue_entity_id === null
      ? reason
      : t("routing.issue_at", { reason, name: labelOf(check.issue_entity_id) });
  }
  return check.needs_approval ? t("routing.needs_approval") : t("routing.ready");
}

/** ルーティング画面。 */
export function RoutingScreen({
  client,
  store,
  engineLink,
  plugins,
  optimistic,
  toasts,
  onClose,
  inOwnWindow = false,
}: RoutingScreenProps) {
  const state = useStore(store);
  const pluginState = useStore(plugins);
  const command = useCommand(client, toasts);
  const [historyOpen, setHistoryOpen] = useState(false);
  const gain = useContinuousGain(client, optimistic);
  // 承認は、承認したときの revision の構成にだけ効く。ステージングし直したら改めて承認が要る。
  const [approvedRevision, setApprovedRevision] = useState<number | null>(null);

  if (state === null) {
    return <EngineWaiting engineLink={engineLink} />;
  }

  const { routing, channels, session } = state;
  const config = editingConfig(routing);
  const check = routing.staged?.check ?? null;
  const pluginName = (pluginId: string) => plugins.find(pluginId)?.name ?? pluginId;
  const labelOf = makeLabelOf(config, routing.applied, channels, session.midi_devices, pluginName);
  const sourceLabelOf = makeSourceLabelOf(session.midi_devices, labelOf);
  const pending = command.isPending(routing.entity_id);
  const approved = approvedRevision === routing.revision;

  const option = (entityId: string): NodeOption => ({ entityId, label: labelOf(entityId) });
  const strips = channels.map((c) => option(c.entity_id));
  const buses = config.buses.map((b) => option(b.entity_id));
  const delays = config.delays.map((d) => option(d.entity_id));
  // 音源はセンドの送り元にはなれるが、送り先にはなれない（音声の入力を持たないため）。
  const instrumentNodes = config.instruments.map((i) => option(i.entity_id));
  const sources = [option("master"), ...strips, ...buses, ...instrumentNodes, ...delays];
  const destinations = [
    option("master"),
    ...buses,
    ...config.outputs.map((o) => option(o.entity_id)),
    ...delays,
  ];

  // 挿せる先はストリップ、バス、Master。挿せるのは音声入力を持つプラグインだけ（VSTi は挿入にしない）。
  const insertTargets = [option("master"), ...strips, ...buses];
  const effects = pluginState.catalog.filter((p) => !p.is_instrument);
  const synths = pluginState.catalog.filter((p) => p.is_instrument);
  const pluginInfo = pluginState.info;
  // 読み込みの状態は適用中の挿入と音源にだけある。ステージング中に足しただけのものには出さない。
  const statusOf = (slotId: string) =>
    routing.applied.inserts.some((i) => i.entity_id === slotId) ||
    routing.applied.instruments.some((i) => i.entity_id === slotId)
      ? pluginInfo?.inserts.find((s) => s.entity_id === slotId)
      : undefined;
  const pluginCommand = (body: PluginCommandBody) => {
    if (pluginInfo !== null) command.send(pluginInfo.entity_id, pluginInfo.revision, body);
  };
  const pluginPending = pluginInfo === null || command.isPending(pluginInfo.entity_id);
  const setTrusted = (pluginId: string, trusted: boolean) =>
    pluginCommand({ type: "set_plugin_trusted", plugin_id: pluginId, trusted });

  const stage = (next: RoutingConfig) =>
    command.send(routing.entity_id, routing.revision, { type: "stage_routing", config: next });
  const canApply =
    check !== null && check.issue === null && (!check.needs_approval || approved) && !pending;

  return (
    <div class="routing-screen">
      <header class="routing-header">
        <button type="button" class="routing-header__back" onClick={onClose}>
          {t(inOwnWindow ? "routing.close" : "routing.back")}
        </button>
        <h1 class="routing-header__title">{t("routing.title")}</h1>
        <p
          class={`routing-header__status${check?.issue != null ? " routing-header__status--issue" : ""}`}
          role="status"
        >
          {statusText(routing, labelOf)}
        </p>
        {check?.needs_approval === true && check.issue === null ? (
          <label class="routing-header__approve">
            <input
              type="checkbox"
              checked={approved}
              disabled={pending}
              onChange={(e) =>
                setApprovedRevision(e.currentTarget.checked ? routing.revision : null)
              }
            />
            {t("routing.approve_loop")}
          </label>
        ) : null}
        <button
          type="button"
          class="routing-header__apply"
          disabled={!canApply}
          onClick={() =>
            command.send(routing.entity_id, routing.revision, {
              type: "commit_routing",
              approve_feedback: check?.needs_approval === true && approved,
            })
          }
        >
          {t("routing.apply")}
        </button>
        <button
          type="button"
          disabled={routing.staged === null || pending}
          onClick={() =>
            command.send(routing.entity_id, routing.revision, { type: "discard_routing" })
          }
        >
          {t("routing.discard")}
        </button>
        <button
          type="button"
          aria-pressed={historyOpen}
          onClick={() => setHistoryOpen((open) => !open)}
        >
          {t("status.history")}
        </button>
      </header>
      <HistorySideBySide toasts={toasts} open={historyOpen} onClose={() => setHistoryOpen(false)}>
        <div class="routing-body">
          <RoutingEditor
            config={config}
            check={check}
            sources={sources}
            destinations={destinations}
            strips={strips}
            labelOf={labelOf}
            newId={(prefix) => nextRoutingId(prefix, routing, config)}
            disabled={pending}
            onChange={stage}
          />
          <div class="routing-editor routing-plugins">
            <InsertsSection
              config={config}
              check={check}
              targets={insertTargets}
              plugins={effects}
              statusOf={statusOf}
              labelOf={labelOf}
              newId={(prefix) => nextRoutingId(prefix, routing, config)}
              disabled={pending}
              onChange={stage}
              onOpenEditor={(insertId) =>
                pluginCommand({ type: "open_plugin_editor", insert_id: insertId })
              }
              pluginDisabled={pluginPending}
              onReload={(insertId) => pluginCommand({ type: "reload_plugin", insert_id: insertId })}
              onSetTrusted={setTrusted}
            />
            <InstrumentsSection
              config={config}
              check={check}
              targets={[option("master"), ...buses]}
              plugins={synths}
              statusOf={statusOf}
              labelOf={labelOf}
              newId={(prefix) => nextRoutingId(prefix, routing, config)}
              disabled={pending}
              onChange={stage}
              onOpenEditor={(instrumentId) =>
                pluginCommand({ type: "open_plugin_editor", insert_id: instrumentId })
              }
              pluginDisabled={pluginPending}
              onReload={(instrumentId) =>
                pluginCommand({ type: "reload_plugin", insert_id: instrumentId })
              }
              onSetTrusted={setTrusted}
            />
            <MidiRoutesSection
              config={config}
              devices={session.midi_devices}
              strips={strips}
              check={check}
              labelOf={labelOf}
              sourceLabelOf={sourceLabelOf}
              newId={(prefix) => nextRoutingId(prefix, routing, config)}
              disabled={pending}
              panicPending={pluginInfo === null || command.isPending(pluginInfo.entity_id)}
              onChange={stage}
              onPanic={() => pluginCommand({ type: "midi_panic" })}
            />
            <PluginScanView
              info={pluginInfo}
              disabled={pluginInfo !== null && command.isPending(pluginInfo.entity_id)}
              onRescan={() => pluginCommand({ type: "rescan_plugins" })}
            />
          </div>
        </div>
      </HistorySideBySide>
      <RouteLevelsView
        levels={routing.levels}
        labelOf={labelOf}
        gainOf={(level) => gain.displayValue(level.entity_id, level.gain_db)}
        isPending={command.isPending}
        onGainInput={gain.onInput}
        onGainCommit={gain.onCommit}
        onToggleMute={(level) =>
          command.send(level.entity_id, level.revision, {
            type: "set_route_mute",
            muted: !level.muted,
          })
        }
      />
      <ToastLayer toasts={toasts} rightInset={historyOpen ? kNotificationHistoryWidthPx : 0} />
    </div>
  );
}
