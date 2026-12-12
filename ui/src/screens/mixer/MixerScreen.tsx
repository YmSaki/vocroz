// SPDX-License-Identifier: AGPL-3.0-only
// 親機のミキサー画面（Container）。
// ストアを購読して描画し、操作をコマンドにしてエンジンへ送る。
//
// レイアウト: 上部のステータス帯、ルーティング画面とメディア画面と映像の画面と外部出力と MIDI の Panic と開発中の機能のツールバー、
// 中央のチャンネル領域（横スクロール）、必要に応じて承認パネルと外部出力のパネルと通知履歴、右端に固定した Master。

import { useState } from "preact/hooks";
import { AboutPanel, kAboutPanelWidthPx } from "../../components/about-panel/AboutPanel";
import { ConfirmDialog } from "../../components/confirm-dialog/ConfirmDialog";
import type { MeterSample } from "../../components/meter/Meter";
import { kNotificationHistoryWidthPx } from "../../components/toast/NotificationHistory";
import { PlannedButton } from "../../components/planned-button/PlannedButton";
import { DiagnosticsButton } from "../../components/diagnostics-button/DiagnosticsButton";
import { UpdateControl } from "../../components/update-control/UpdateControl";
import { t, type MessageKey } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import { kUnknownBuild, type BuildInfo } from "../../ipc/launch-config";
import type { LinkStatsStore } from "../../state/link-stats-store";
import type { MeterStore } from "../../state/meter-store";
import type { EngineLinkStore } from "../../state/engine-link-store";
import type { MixerStore } from "../../state/mixer-store";
import type { OptimisticStore } from "../../state/optimistic-store";
import type { PluginStore } from "../../state/plugin-store";
import type { ToastStore } from "../../state/toast-store";
import type { DiagnosticsStore } from "../../state/diagnostics-store";
import type { UpdateStore } from "../../state/update-store";
import { useStore } from "../../state/use-store";
import { EngineWaiting } from "../shared/EngineWaiting";
import { notifyPlanned } from "../shared/feedback";
import { NotificationHistoryLayer } from "../shared/NotificationHistoryLayer";
import { loadThirdPartyNotices, useThirdPartyNotices } from "../shared/third-party-notices";
import { ToastLayer } from "../shared/ToastLayer";
import { useCommand } from "../shared/use-command";
import { useContinuousGain } from "../shared/use-continuous-gain";
import { useDiagnostics } from "../shared/use-diagnostics";
import { useUpdate } from "../shared/use-update";
import { ApprovalPanel, kApprovalPanelWidthPx } from "./ApprovalPanel";
import { ChannelStripView } from "./ChannelStripView";
import { ExternalOutputPanel, kExternalOutputPanelWidthPx } from "./ExternalOutputPanel";
import { MasterStripView, kMasterStripWidthPx } from "./MasterStripView";
import { StatusBar } from "./StatusBar";
import { isStripWarning } from "./strip-status";
import "./MixerScreen.css";

/** ミキサー画面の props。依存はコンポジション（main.ts）から注入する。 */
export interface MixerScreenProps {
  client: EngineClient;
  store: MixerStore;
  /** エンジンとの経路の状態。スナップショットがない間の表示を選ぶ。 */
  engineLink: EngineLinkStore;
  optimistic: OptimisticStore;
  meters: MeterStore;
  linkStats: LinkStatsStore;
  toasts: ToastStore;
  /** 更新の確認と適用の状態（remote-pa が持つ）。 */
  updates: UpdateStore;
  /** 診断レポートの作成の状態（remote-pa が持つ）。 */
  diagnostics: DiagnosticsStore;
  /** プラグインの状態。MIDI の Panic の送り先（entity "plugins"）に使う。 */
  plugins: PluginStore;
  /** ルーティング画面を開く。 */
  onOpenRouting: () => void;
  /** メディア画面（録音とメディアプレイヤー）を開く。 */
  onOpenMedia: () => void;
  /** 映像の画面（Production Editor）を開く。 */
  onOpenProduction: () => void;
  /** クリップボードへの書き込み。テストで差し替えられるようにする。 */
  writeClipboard?: (text: string) => Promise<void>;
  /** 「このアプリについて」に出すビルド時の情報。 */
  build?: BuildInfo;
  /** 第三者のライセンス文の読み込み。テストで差し替えられるようにする。 */
  loadNotices?: () => Promise<string>;
}

/** 今後のバージョンで実装する機能。ボタンは置くが、押しても「開発中」と知らせるだけにする。 */
export const kMixerPlannedFeatures: readonly MessageKey[] = [
  "feature.virtual_device",
  "feature.vst",
];

const defaultWriteClipboard = (text: string) => navigator.clipboard.writeText(text);

/** 親機のミキサー画面。 */
export function MixerScreen({
  client,
  store,
  engineLink,
  optimistic,
  meters,
  linkStats,
  toasts,
  updates: updateStore,
  diagnostics: diagnosticsStore,
  plugins,
  onOpenRouting,
  onOpenMedia,
  onOpenProduction,
  writeClipboard = defaultWriteClipboard,
  build = kUnknownBuild,
  loadNotices = loadThirdPartyNotices,
}: MixerScreenProps) {
  const state = useStore(store);
  const links = useStore(linkStats);
  const pluginInfo = useStore(plugins).info;
  const gain = useContinuousGain(client, optimistic);
  const command = useCommand(client, toasts);
  const updates = useUpdate(client, updateStore, toasts);
  const diagnostics = useDiagnostics(client, diagnosticsStore, toasts);
  const [approvalOpen, setApprovalOpen] = useState(false);
  const [historyOpen, setHistoryOpen] = useState(false);
  const [aboutOpen, setAboutOpen] = useState(false);
  const notices = useThirdPartyNotices(aboutOpen, loadNotices);
  const [externalOpen, setExternalOpen] = useState(false);
  const [confirmEnd, setConfirmEnd] = useState(false);
  // 選択は表示上の強調だけで、エンジンの状態ではない。
  const [selected, setSelected] = useState<string | null>(null);

  if (state === null) {
    return <EngineWaiting engineLink={engineLink} />;
  }

  const { session, channels, master, pending, external_output: externalOutput } = state;
  const readMeter = (entityId: string) => (): MeterSample | undefined => {
    const reading = meters.read(entityId);
    return reading === undefined
      ? undefined
      : { levelDb: reading.levelDb, ageMs: meters.now() - reading.receivedAt };
  };
  const connectedCount = channels.filter(
    (c) => c.connection_state === "CONNECTED" || c.connection_state === "RECONNECTING",
  ).length;
  const warningCount =
    channels.filter(isStripWarning).length + (session.output_device_state === "LOST" ? 1 : 0);

  const copyInvite = () => {
    if (session.invite_url === null) return;
    writeClipboard(session.invite_url).then(
      () => toasts.push("info", t("toast.invite_copied")),
      () => toasts.push("error", t("toast.invite_copy_failed")),
    );
  };

  return (
    <div class="mixer-screen">
      <StatusBar
        session={session}
        connectedCount={connectedCount}
        warningCount={warningCount}
        pendingCount={pending.length}
        sessionPending={command.isPending(session.entity_id)}
        approvalOpen={approvalOpen}
        historyOpen={historyOpen}
        aboutOpen={aboutOpen}
        onSetLatencyTarget={(targetMs) =>
          command.send(session.entity_id, session.revision, {
            type: "set_latency_target",
            target_ms: targetMs,
          })
        }
        onCreateSession={() =>
          command.send(session.entity_id, session.revision, { type: "create_session" })
        }
        onSelectOutput={(deviceId) =>
          command.send(session.entity_id, session.revision, {
            type: "select_output",
            device_id: deviceId,
          })
        }
        onEndSession={() => setConfirmEnd(true)}
        onCopyInvite={copyInvite}
        onRevokeInvite={() =>
          command.send(session.entity_id, session.revision, { type: "revoke_invite" })
        }
        onToggleApproval={() => setApprovalOpen((open) => !open)}
        onToggleHistory={() => setHistoryOpen((open) => !open)}
        onToggleAbout={() => setAboutOpen((open) => !open)}
        updateControl={
          <UpdateControl
            update={updates.update}
            pending={updates.pending}
            onCheck={updates.check}
            onApply={updates.apply}
          />
        }
      />
      <nav class="mixer-toolbar" aria-label={t("mixer.toolbar")}>
        <button type="button" class="mixer-toolbar__button" onClick={onOpenRouting}>
          {t("feature.routing")}
        </button>
        <button type="button" class="mixer-toolbar__button" onClick={onOpenMedia}>
          {t("feature.media")}
        </button>
        <button type="button" class="mixer-toolbar__button" onClick={onOpenProduction}>
          {t("feature.video")}
        </button>
        {/* 音源（VSTi）と MIDI の経路はルーティング画面で編集する（docs/adr/0056-instrument-and-midi-routing.md）。 */}
        <button type="button" class="mixer-toolbar__button" onClick={onOpenRouting}>
          {t("feature.midi")}
        </button>
        {/* 鳴りっぱなしのノートは本番中にすぐ止めたいので、ルーティング画面を開かずに押せるようにする。 */}
        <button
          type="button"
          class="mixer-toolbar__button midi-panic"
          disabled={pluginInfo === null || command.isPending(pluginInfo.entity_id)}
          onClick={() => {
            if (pluginInfo === null) return;
            command.send(pluginInfo.entity_id, pluginInfo.revision, { type: "midi_panic" });
          }}
        >
          {t("midi.panic")}
        </button>
        <button
          type="button"
          class="mixer-toolbar__button"
          aria-pressed={externalOpen}
          onClick={() => setExternalOpen((open) => !open)}
        >
          {t("feature.external_output")}
        </button>
        <DiagnosticsButton
          className="mixer-toolbar__button"
          diagnostics={diagnostics.diagnostics}
          pending={diagnostics.pending}
          onCreate={diagnostics.create}
        />
        {kMixerPlannedFeatures.map((feature) => (
          <PlannedButton
            key={feature}
            text={t(feature)}
            title={t("feature.planned_hint")}
            onClick={() => notifyPlanned(feature, toasts)}
          />
        ))}
      </nav>
      <div class="mixer-main">
        <div class="mixer-channels" aria-label={t("mixer.channels")}>
          {channels.length === 0 ? (
            <p class="mixer-channels__empty">{t("mixer.no_channels")}</p>
          ) : (
            channels.map((channel) => (
              <ChannelStripView
                key={channel.entity_id}
                channel={channel}
                gainDb={gain.displayValue(channel.entity_id, channel.gain_db)}
                mutePending={command.isPending(channel.entity_id)}
                selected={selected === channel.entity_id}
                link={links[channel.entity_id]}
                readMeter={readMeter(channel.entity_id)}
                onGainInput={(value) => gain.onInput(channel.entity_id, value)}
                onGainCommit={(value) => gain.onCommit(channel.entity_id, value)}
                onToggleMute={() =>
                  command.send(channel.entity_id, channel.revision, {
                    type: "set_channel_mute",
                    muted: !channel.channel_muted,
                  })
                }
                onToggleReturn={() =>
                  command.send(channel.entity_id, channel.revision, {
                    type: "set_return_mute",
                    muted: !channel.return_muted,
                  })
                }
                onSelect={() =>
                  setSelected((current) =>
                    current === channel.entity_id ? null : channel.entity_id,
                  )
                }
                onRemove={() =>
                  command.send(channel.entity_id, channel.revision, { type: "remove_strip" })
                }
                onOpenInserts={onOpenRouting}
              />
            ))
          )}
        </div>
        {approvalOpen ? (
          <ApprovalPanel
            pending={pending}
            isPending={command.isPending}
            onApprove={(p) =>
              command.send(p.entity_id, p.revision, { type: "approve_participant" })
            }
            onReject={(p) => command.send(p.entity_id, p.revision, { type: "reject_participant" })}
            onClose={() => setApprovalOpen(false)}
          />
        ) : null}
        {externalOpen ? (
          <ExternalOutputPanel
            output={externalOutput}
            buses={state.routing.applied.buses}
            pending={command.isPending(externalOutput.entity_id)}
            onSaveConfig={(config) =>
              command.send(externalOutput.entity_id, externalOutput.revision, {
                type: "set_external_output_config",
                config,
              })
            }
            onSetKey={(key) =>
              command.send(externalOutput.entity_id, externalOutput.revision, {
                type: "set_external_output_key",
                key,
              })
            }
            onSetRunning={(running) =>
              command.send(externalOutput.entity_id, externalOutput.revision, {
                type: "set_external_output_running",
                running,
              })
            }
            onTest={() =>
              command.send(externalOutput.entity_id, externalOutput.revision, {
                type: "test_external_output",
              })
            }
            onCopyKey={(key) =>
              writeClipboard(key).then(
                () => toasts.push("info", t("external_output.key_copied")),
                () => toasts.push("error", t("external_output.key_copy_failed")),
              )
            }
            onClose={() => setExternalOpen(false)}
          />
        ) : null}
        {historyOpen ? (
          <NotificationHistoryLayer toasts={toasts} onClose={() => setHistoryOpen(false)} />
        ) : null}
        {aboutOpen ? (
          <AboutPanel
            version={build.version}
            sourceUrl={build.sourceUrl}
            sourceRevision={build.sourceRevision}
            notices={notices}
            onClose={() => setAboutOpen(false)}
          />
        ) : null}
        <MasterStripView
          master={master}
          gainDb={gain.displayValue(master.entity_id, master.gain_db)}
          mutePending={command.isPending(master.entity_id)}
          readMeter={readMeter(master.entity_id)}
          onGainInput={(value) => gain.onInput(master.entity_id, value)}
          onGainCommit={(value) => gain.onCommit(master.entity_id, value)}
          onToggleMute={() =>
            command.send(master.entity_id, master.revision, {
              type: "set_master_mute",
              muted: !master.master_muted,
            })
          }
        />
      </div>
      <ToastLayer
        toasts={toasts}
        rightInset={
          kMasterStripWidthPx +
          (approvalOpen ? kApprovalPanelWidthPx : 0) +
          (externalOpen ? kExternalOutputPanelWidthPx : 0) +
          (historyOpen ? kNotificationHistoryWidthPx : 0) +
          (aboutOpen ? kAboutPanelWidthPx : 0)
        }
      />
      {confirmEnd ? (
        <ConfirmDialog
          title={t("confirm.end_session_title")}
          message={t("confirm.end_session_message")}
          confirmText={t("confirm.end_session_confirm")}
          cancelText={t("common.cancel")}
          onCancel={() => setConfirmEnd(false)}
          onConfirm={() => {
            setConfirmEnd(false);
            command.send(session.entity_id, session.revision, { type: "end_session" });
          }}
        />
      ) : null}
    </div>
  );
}
