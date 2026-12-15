// SPDX-License-Identifier: AGPL-3.0-only
// 映像の画面 Production Editor（Container。docs/adr/0046-video-architecture.md）。
// シーンの一覧と切り替え、ソースの追加と削除、編集中のシーンのレイヤーの配置、番組のプレビューを置く。
// JUCE 上ではルーティング画面やメディア画面と同じく別の窓で開き、窓を閉じても映像と音声の処理は続く。
//
// - 離散の操作（ソースとシーンの追加と削除、Z-order、名前、番組の切り替え、キャンバス）は ACK を待って
//   表示を変える。応答を待つ間は同じ対象の操作を受け付けない。
// - レイヤーの位置、大きさ、切り抜き、不透明度のドラッグは連続値のコマンドで送り、操作中だけ手元の値を
//   表示する（楽観的更新。AGENTS.md 第 12 節）。
// - 番組に出ていないシーンの編集は番組に出ず、「番組に出す」で一度に出る（スタジオモード）。
// - プレビューは画面が出ている間だけ購読する。
// - 映像の外部出力（SRT）は右の列の欄で設定し、開始と停止、接続テストを行う。接続中と送信中は受信側の
//   解像度を途中で変えないよう、キャンバスを変えられない（エンジンも断る）。
// - 録画はエンジンの状態を出す。取り込む対象の一覧から選ぶ操作は開発中。

import { useState } from "preact/hooks";
import { kNotificationHistoryWidthPx } from "../../components/toast/NotificationHistory";
import { ConfirmDialog } from "../../components/confirm-dialog/ConfirmDialog";
import { LayerStage, type StageLayer } from "../../components/layer-stage/LayerStage";
import { t } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import type {
  DiscreteCommandBody,
  VideoCanvas,
  VideoLayerGeometry,
  VideoRecorder,
  VideoScene,
  VideoSource,
} from "../../ipc/messages";
import type { EngineLinkStore } from "../../state/engine-link-store";
import type { OptimisticStore } from "../../state/optimistic-store";
import type { ToastStore } from "../../state/toast-store";
import { useStore } from "../../state/use-store";
import type { VideoStore } from "../../state/video-store";
import { EngineWaiting } from "../shared/EngineWaiting";
import { notifyPlanned } from "../shared/feedback";
import { HistorySideBySide } from "../shared/NotificationHistoryLayer";
import { ToastLayer } from "../shared/ToastLayer";
import { useCommand } from "../shared/use-command";
import { LayerPanel } from "./LayerPanel";
import {
  addLayer,
  kMaxLayersPerScene,
  kMaxScenes,
  kMaxSources,
  moveLayer,
  newVideoId,
  removeLayer,
} from "./production-edit";
import { ProgramPreview } from "./ProgramPreview";
import { ScenePanel, sceneLabel } from "./ScenePanel";
import { SourceForm } from "./SourceForm";
import { SourcePanel, sourceLabel } from "./SourcePanel";
import { useLayerGeometry } from "./use-layer-geometry";
import { VideoRecordingControls } from "./VideoRecordingControls";
import { VideoOutputPanel } from "./VideoOutputPanel";
import { usePreviewSubscription } from "./use-preview-subscription";
import "./ProductionScreen.css";

/** 映像の画面の props。依存はコンポジション（main.ts）から注入する。 */
export interface ProductionScreenProps {
  client: EngineClient;
  video: VideoStore;
  /** エンジンとの経路の状態。状態がない間の表示を選ぶ。 */
  engineLink: EngineLinkStore;
  /** レイヤーの配置のドラッグの楽観的更新。 */
  layerDrags: OptimisticStore<VideoLayerGeometry>;
  toasts: ToastStore;
  /** 画面を閉じる。同じ窓で開いたときはミキサー画面に戻り、別の窓で開いたときは窓を閉じる。 */
  onClose: () => void;
  /** 別の窓で開いているか。閉じるボタンの文言を変える。 */
  inOwnWindow?: boolean;
}

/** 選べるキャンバス。エンジンが受け付ける組み合わせ（1920×1080 か 1280×720、30 か 60 fps）。 */
const kCanvases: readonly VideoCanvas[] = [
  { width: 1920, height: 1080, fps: 30 },
  { width: 1920, height: 1080, fps: 60 },
  { width: 1280, height: 720, fps: 30 },
  { width: 1280, height: 720, fps: 60 },
];

function canvasKey(canvas: VideoCanvas): string {
  return `${canvas.width}x${canvas.height}@${canvas.fps}`;
}

/** 削除の確認の対象。 */
type RemoveTarget = { kind: "source"; id: string } | { kind: "scene"; id: string };

/** ソースの入力欄の開き方。 */
type SourceFormMode = { mode: "add" } | { mode: "edit"; sourceId: string };

/** 映像の画面。 */
export function ProductionScreen({
  client,
  video: videoStore,
  engineLink,
  layerDrags,
  toasts,
  onClose,
  inOwnWindow = false,
}: ProductionScreenProps) {
  const state = useStore(videoStore);
  const link = useStore(engineLink);
  const command = useCommand(client, toasts);
  const [historyOpen, setHistoryOpen] = useState(false);
  const geometry = useLayerGeometry(client, layerDrags);
  // 編集するシーン、選んだレイヤー、入力欄の開閉は表示の上の選択で、エンジンの状態ではない。
  const [editSceneId, setEditSceneId] = useState<string | null>(null);
  const [selectedLayerId, setSelectedLayerId] = useState<string | null>(null);
  const [sourceForm, setSourceForm] = useState<SourceFormMode | null>(null);
  const [confirmRemove, setConfirmRemove] = useState<RemoveTarget | null>(null);
  const [outputOpen, setOutputOpen] = useState(false);
  const [recorderBeforeCommand, setRecorderBeforeCommand] = useState<VideoRecorder | null>(null);
  const video = link === "attached" ? state.video : null;
  usePreviewSubscription(client, video);

  if (video === null) {
    return <EngineWaiting engineLink={engineLink} />;
  }

  const sources = video.source_ids
    .map((id) => state.sources.get(id))
    .filter((s): s is VideoSource => s !== undefined);
  const scenes = video.scene_ids
    .map((id) => state.scenes.get(id))
    .filter((s): s is VideoScene => s !== undefined);
  // 選んでいなければ（消えたときも）、番組のシーン、なければ最初のシーンを編集する。
  const editScene =
    scenes.find((s) => s.entity_id === editSceneId) ??
    scenes.find((s) => s.entity_id === video.program_scene_id) ??
    scenes[0];
  const layers = editScene?.config.layers ?? [];
  const selectedLayer = layers.find((l) => l.layer_id === selectedLayerId)?.layer_id ?? null;
  const sendVideo = (body: DiscreteCommandBody) =>
    command.send(video.entity_id, video.revision, body);
  const sendScene = (scene: VideoScene, config: VideoScene["config"]) =>
    command.send(scene.entity_id, scene.revision, { type: "set_video_scene", config });
  const labelOf = (sourceId: string) => sourceLabel(state.sources.get(sourceId), sourceId);
  const stageLayers: StageLayer[] = layers.map((layer) => {
    const status = state.sources.get(layer.source_id)?.status;
    return {
      id: layer.layer_id,
      label: labelOf(layer.source_id),
      geometry: geometry.displayValue(layer.layer_id, layer.geometry),
      warning: status === "LOST" || status === "UNSUPPORTED",
    };
  });
  const output = state.output;
  const recorder = state.recorder;
  const recorderPending = recorder !== null && command.isPending(recorder.entity_id);
  const lockingRecording = recorder?.state === "RECORDING" || recorderPending;
  const canvasLockReason = lockingRecording
    ? t("production.recording_canvas_locked")
    : output !== null && (output.state === "CONNECTING" || output.state === "RUNNING")
      ? t("production.canvas_locked")
      : undefined;
  const editingSource =
    sourceForm?.mode === "edit" ? state.sources.get(sourceForm.sourceId) : undefined;

  const confirmText = (target: RemoveTarget): { title: string; message: string } => {
    if (target.kind === "source") {
      const name = labelOf(target.id);
      return {
        title: t("production.source_remove_title", { name }),
        message: t("production.source_remove_message"),
      };
    }
    const scene = state.scenes.get(target.id);
    const name = scene === undefined ? target.id : sceneLabel(scene);
    return {
      title: t("production.scene_remove_title", { name }),
      message: t("production.scene_remove_message"),
    };
  };

  return (
    <div class="production-screen">
      <header class="production-header">
        <button type="button" onClick={onClose}>
          {t(inOwnWindow ? "production.close" : "production.back")}
        </button>
        <h1 class="production-header__title">{t("production.title")}</h1>
        <span class={`process-state process-state--${(state.process ?? "STOPPED").toLowerCase()}`}>
          {t(`production.process.${state.process ?? "STOPPED"}`)}
        </span>
        {state.process === "FAILED" && (
          <button
            type="button"
            disabled={command.isPending(video.entity_id)}
            onClick={() => sendVideo({ type: "restart_video_process" })}
          >
            {t("production.restart")}
          </button>
        )}
        <label class="production-field production-field--inline">
          <span>{t("production.canvas")}</span>
          <select
            value={canvasKey(video.canvas)}
            title={canvasLockReason}
            disabled={command.isPending(video.entity_id) || canvasLockReason !== undefined}
            onChange={(e) => {
              const canvas = kCanvases.find((c) => canvasKey(c) === e.currentTarget.value);
              if (canvas !== undefined) sendVideo({ type: "set_video_canvas", canvas });
              // ACK の後に届く値で選択を戻すまで、選んだ値を出したままにしない。
              e.currentTarget.value = canvasKey(video.canvas);
            }}
          >
            {kCanvases.map((c) => (
              <option key={canvasKey(c)} value={canvasKey(c)}>
                {t("production.canvas_option", { width: c.width, height: c.height, fps: c.fps })}
              </option>
            ))}
          </select>
        </label>
        <span class="production-header__spacer" />
        {output !== null && (
          <button
            type="button"
            aria-pressed={outputOpen}
            onClick={() => setOutputOpen((open) => !open)}
          >
            {t("production.output_toggle")}
            {output.state !== "STOPPED" && (
              <span class={`video-output-state video-output-state--${output.state.toLowerCase()}`}>
                {" "}
                {t(`video_output.state.${output.state}`)}
              </span>
            )}
          </button>
        )}
        {recorder !== null && (
          <VideoRecordingControls
            recorder={recorderPending ? (recorderBeforeCommand ?? recorder) : recorder}
            pending={recorderPending}
            onSetRecording={(recording) => {
              setRecorderBeforeCommand(recorder);
              command.send(recorder.entity_id, recorder.revision, {
                type: "set_video_recording",
                recording,
              });
            }}
          />
        )}
        <button
          type="button"
          aria-pressed={historyOpen}
          onClick={() => setHistoryOpen((open) => !open)}
        >
          {t("status.history")}
        </button>
      </header>
      <HistorySideBySide toasts={toasts} open={historyOpen} onClose={() => setHistoryOpen(false)}>
        <div class="production-body">
          <div class="production-column">
            <ScenePanel
              scenes={scenes}
              programSceneId={video.program_scene_id}
              editSceneId={editScene?.entity_id ?? null}
              videoPending={command.isPending(video.entity_id)}
              full={scenes.length >= kMaxScenes}
              isPending={command.isPending}
              onEdit={(id) => {
                setEditSceneId(id);
                setSelectedLayerId(null);
              }}
              onProgram={(id) => sendVideo({ type: "set_program_scene", scene_id: id })}
              onAdd={() => {
                const id = newVideoId("scene-");
                sendVideo({
                  type: "add_video_scene",
                  scene_id: id,
                  config: {
                    name: t("production.new_scene_name", { n: scenes.length + 1 }),
                    layers: [],
                  },
                });
                // 届いたら編集する。届くまでは今のシーンのまま。
                setEditSceneId(id);
                setSelectedLayerId(null);
              }}
              onRemove={(id) => setConfirmRemove({ kind: "scene", id })}
            />
            <SourcePanel
              sources={sources}
              canAddToScene={
                editScene !== undefined &&
                layers.length < kMaxLayersPerScene &&
                !command.isPending(editScene.entity_id)
              }
              full={sources.length >= kMaxSources || command.isPending(video.entity_id)}
              isPending={command.isPending}
              onNew={() => setSourceForm({ mode: "add" })}
              onAddToScene={(sourceId) => {
                if (editScene === undefined) return;
                const layerId = newVideoId("layer-");
                sendScene(editScene, addLayer(editScene.config, layerId, sourceId));
                setSelectedLayerId(layerId);
              }}
              onEdit={(sourceId) => setSourceForm({ mode: "edit", sourceId })}
              onRemove={(id) => setConfirmRemove({ kind: "source", id })}
            />
            {sourceForm !== null && (
              <SourceForm
                key={sourceForm.mode === "edit" ? sourceForm.sourceId : "add"}
                initial={editingSource?.config}
                pending={
                  sourceForm.mode === "edit"
                    ? command.isPending(sourceForm.sourceId)
                    : command.isPending(video.entity_id)
                }
                onCancel={() => setSourceForm(null)}
                onPickPlanned={() => notifyPlanned("production.pick_target", toasts)}
                onSubmit={(config) => {
                  if (sourceForm.mode === "edit") {
                    if (editingSource !== undefined) {
                      command.send(editingSource.entity_id, editingSource.revision, {
                        type: "set_video_source",
                        config,
                      });
                    }
                  } else {
                    sendVideo({ type: "add_video_source", source_id: newVideoId("src-"), config });
                  }
                  setSourceForm(null);
                }}
              />
            )}
          </div>
          <div class="production-center">
            <h2 class="production-center__title">
              {editScene === undefined
                ? t("production.no_scene_selected")
                : t(
                    editScene.entity_id === video.program_scene_id
                      ? "production.editing_program"
                      : "production.editing_preview",
                    { name: sceneLabel(editScene) },
                  )}
            </h2>
            {editScene !== undefined && (
              <LayerStage
                aspect={video.canvas.width / video.canvas.height}
                layers={stageLayers}
                selectedId={selectedLayer}
                label={t("production.stage")}
                onSelect={setSelectedLayerId}
                onChange={geometry.onInput}
                onCommit={geometry.onCommit}
              />
            )}
            {editScene !== undefined && (
              <LayerPanel
                scene={editScene}
                layers={layers}
                selectedLayerId={selectedLayer}
                labelOf={(layer) => labelOf(layer.source_id)}
                geometryOf={(layer) => geometry.displayValue(layer.layer_id, layer.geometry)}
                pending={command.isPending(editScene.entity_id)}
                onSelect={setSelectedLayerId}
                onRename={(name) => sendScene(editScene, { ...editScene.config, name })}
                onMove={(layerId, direction) => {
                  const next = moveLayer(editScene.config, layerId, direction);
                  if (next !== undefined) sendScene(editScene, next);
                }}
                onRemove={(layerId) => sendScene(editScene, removeLayer(editScene.config, layerId))}
                onGeometryInput={geometry.onInput}
                onGeometryCommit={geometry.onCommit}
              />
            )}
          </div>
          <div class="production-side">
            <ProgramPreview client={client} process={state.process} />
            <p class="production-hint">{t("production.preview_hint")}</p>
            {output !== null && outputOpen && (
              <VideoOutputPanel
                output={output}
                pending={command.isPending(output.entity_id)}
                onSaveConfig={(config) =>
                  command.send(output.entity_id, output.revision, {
                    type: "set_video_output_config",
                    config,
                  })
                }
                onSetPassphrase={(passphrase) =>
                  command.send(output.entity_id, output.revision, {
                    type: "set_video_output_passphrase",
                    passphrase,
                  })
                }
                onSetRunning={(running) =>
                  command.send(output.entity_id, output.revision, {
                    type: "set_video_output_running",
                    running,
                  })
                }
                onTest={() =>
                  command.send(output.entity_id, output.revision, { type: "test_video_output" })
                }
              />
            )}
          </div>
        </div>
      </HistorySideBySide>
      {confirmRemove !== null && (
        <ConfirmDialog
          {...confirmText(confirmRemove)}
          confirmText={t("production.remove")}
          cancelText={t("common.cancel")}
          onCancel={() => setConfirmRemove(null)}
          onConfirm={() => {
            const target = confirmRemove;
            setConfirmRemove(null);
            const entity =
              target.kind === "source" ? state.sources.get(target.id) : state.scenes.get(target.id);
            if (entity === undefined) return;
            command.send(entity.entity_id, entity.revision, {
              type: target.kind === "source" ? "remove_video_source" : "remove_video_scene",
            });
          }}
        />
      )}
      <ToastLayer toasts={toasts} rightInset={historyOpen ? kNotificationHistoryWidthPx : 0} />
    </div>
  );
}
