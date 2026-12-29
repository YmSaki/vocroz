// SPDX-License-Identifier: AGPL-3.0-only
// フェイクエンジンの映像（Production Editor の相手）。pa-engine の session（VideoDesk と HostCommandHandler）と
// 映像のプロセス（pa-video）を簡略化して、ソースとシーンの編集、番組の切り替え、レイヤーのドラッグ、
// プレビューの購読、映像のプロセスの起動と失敗を再現する。
// 規則の正本は C++ 側（modules/video の VideoProduction と production_rules、modules/session の video_desk、
// docs/adr/0046-video-architecture.md）で、ここは画面の開発と手動の確認のための写しである。
// プレビューは、ブラウザーでは番組のシーンのレイヤーを枠で描いた画像を作り、作れない環境（テスト）では
// 小さな黒い JPEG を送る。

import { kBrowserTimers, type Timers } from "../../utils/timers";
import type {
  DiscreteCommand,
  EngineToUiMessage,
  ErrorCode,
  SetVideoLayerGeometryCommand,
  VideoCanvas,
  VideoInfo,
  VideoLayerGeometry,
  VideoProcessState,
  VideoRecorder,
  VideoRecorderResult,
  VideoScene,
  VideoSceneConfig,
  VideoSource,
  VideoSourceConfig,
} from "../messages";
import { FakeVideoOutput, kFakeVideoOutputId } from "./fake-video-output";

/** 映像の全体の entity。 */
export const kFakeVideoId = "video";
const kRecorderId = "video_recorder";
/** 映像のプロセスが起動してから動き出すまでの時間（ms）。起動中の表示を画面で確かめられる長さにする。 */
const kStartDelayMs = 300;
/** プレビューを送る間隔（ms）。エンジンと同じく最大 10 fps。 */
const kPreviewIntervalMs = 100;
/** 上限。エンジンの kMaxVideoSources、kMaxVideoScenes、kMaxVideoLayersPerScene と同じ値。 */
const kMaxSources = 32;
const kMaxScenes = 32;
const kMaxLayers = 16;
/** 位置と大きさの上限。エンジンの kMaxLayerExtent と同じ値。 */
const kMaxExtent = 4;
/** プレビューの大きさ。エンジンの kPreviewSize と同じ 480×270。 */
const kPreviewWidth = 480;
const kPreviewHeight = 270;
/** 画像を作れない環境で送る、16×9 の黒い JPEG。 */
const kBlackJpeg =
  "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABALDA4MChAODQ4SERATGCgaGBYWGDEjJR0oOjM9PDkzODdASFxOQERXRTc4UG1RV19iZ2hnPk1xeXBkeFxlZ2P/2wBDARESEhgVGC8aGi9jQjhCY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2P/wAARCAAJABADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDz+iiigD//2Q==";

/** コマンドの適用の結果。 */
export type VideoChange = { ok: true; revision: number } | { ok: false; error: ErrorCode };

/** 映像のコマンド。 */
export type VideoCommand = Extract<
  DiscreteCommand,
  {
    type:
      | "add_video_source"
      | "set_video_source"
      | "remove_video_source"
      | "add_video_scene"
      | "set_video_scene"
      | "remove_video_scene"
      | "set_program_scene"
      | "set_video_canvas"
      | "set_video_preview"
      | "restart_video_process"
      | "set_video_recording";
  }
>;

/** 映像のコマンドか。 */
export function isVideoCommand(command: DiscreteCommand): command is VideoCommand {
  switch (command.type) {
    case "add_video_source":
    case "set_video_source":
    case "remove_video_source":
    case "add_video_scene":
    case "set_video_scene":
    case "remove_video_scene":
    case "set_program_scene":
    case "set_video_canvas":
    case "set_video_preview":
    case "restart_video_process":
    case "set_video_recording":
      return true;
    default:
      return false;
  }
}

function source(id: string, config: Partial<VideoSourceConfig>): VideoSource {
  return {
    entity_id: id,
    revision: 1,
    config: {
      name: "",
      kind: "STILL_IMAGE",
      path: "",
      window_executable: "",
      window_title: "",
      display_device: "",
      capture_cursor: false,
      ...config,
    },
    // 映像のプロセスが探すまでは PENDING。
    status: "PENDING",
  };
}

function geometry(patch: Partial<VideoLayerGeometry> = {}): VideoLayerGeometry {
  return {
    x: 0,
    y: 0,
    width: 1,
    height: 1,
    crop_left: 0,
    crop_top: 0,
    crop_right: 0,
    crop_bottom: 0,
    opacity: 1,
    ...patch,
  };
}

function isValidGeometry(g: VideoLayerGeometry): boolean {
  const inRange = (v: number, min: number, max: number) =>
    Number.isFinite(v) && v >= min && v <= max;
  return (
    inRange(g.x, -kMaxExtent, kMaxExtent) &&
    inRange(g.y, -kMaxExtent, kMaxExtent) &&
    inRange(g.width, 0, kMaxExtent) &&
    g.width > 0 &&
    inRange(g.height, 0, kMaxExtent) &&
    g.height > 0 &&
    [g.crop_left, g.crop_top, g.crop_right, g.crop_bottom].every((c) => inRange(c, 0, 1)) &&
    g.crop_left + g.crop_right < 1 &&
    g.crop_top + g.crop_bottom < 1 &&
    inRange(g.opacity, 0, 1)
  );
}

function isValidSource(config: VideoSourceConfig): boolean {
  switch (config.kind) {
    case "STILL_IMAGE":
      return (
        config.path !== "" &&
        !config.path.startsWith("/") &&
        !/[\\:]/.test(config.path) &&
        config.path.split("/").every((e) => e !== "" && e !== "." && e !== "..") &&
        config.window_executable === "" &&
        config.window_title === "" &&
        config.display_device === ""
      );
    case "WINDOW":
      return (
        config.window_executable !== "" &&
        config.window_title !== "" &&
        config.path === "" &&
        config.display_device === ""
      );
    case "DISPLAY":
      return (
        config.display_device !== "" &&
        config.path === "" &&
        config.window_executable === "" &&
        config.window_title === ""
      );
  }
}

/** フェイクエンジンの映像。 */
export class FakeVideo {
  private info: VideoInfo;
  private readonly sources = new Map<string, VideoSource>();
  private readonly scenes = new Map<string, VideoScene>();
  private process: VideoProcessState = "STOPPED";
  private recorder: VideoRecorder = {
    entity_id: kRecorderId,
    revision: 1,
    state: "STOPPED",
    take: null,
    last_result: null,
  };
  private takeNumber = 0;
  private preview = false;
  private sincePreviewMs = 0;
  /** レイヤーのドラッグの、送り元とレイヤーごとの適用済みの seq（SetGain と同じ後勝ち）。 */
  private readonly geometrySeq = new Map<string, number>();
  private previewSerial = 0;
  /** 映像の外部出力。送るのは映像のプロセスなので、プロセスの起動と失敗をここから伝える。 */
  readonly output: FakeVideoOutput;

  /**
   * @param emit UI へのメッセージの送り先
   * @param timers タイマー（起動の遅れ）
   * @param demo 画面を一通り確かめられるソースとシーンを置くか
   */
  constructor(
    private readonly emit: (message: EngineToUiMessage) => void,
    private readonly timers: Timers = kBrowserTimers,
    demo = true,
  ) {
    this.info = {
      entity_id: kFakeVideoId,
      revision: 1,
      canvas: { width: 1920, height: 1080, fps: 30 },
      program_scene_id: null,
      source_ids: [],
      scene_ids: [],
    };
    this.output = new FakeVideoOutput(emit, { ensureStarted: () => this.ensureProcess() }, timers);
    if (demo) this.seedDemo();
  }

  /** 映像の全体（テストでの確認用）。 */
  video(): VideoInfo {
    return this.info;
  }

  /** ソース（テストでの確認用）。 */
  source(id: string): VideoSource | undefined {
    return this.sources.get(id);
  }

  /** シーン（テストでの確認用）。 */
  scene(id: string): VideoScene | undefined {
    return this.scenes.get(id);
  }

  /** プレビューを購読しているか（テストでの確認用）。 */
  previewEnabled(): boolean {
    return this.preview;
  }

  /** 映像のプロセスの状態（テストでの確認用）。 */
  processState(): VideoProcessState {
    return this.process;
  }

  /**
   * entity の今の revision。映像の entity でなければ undefined。
   * @param entityId entity
   */
  revisionOf(entityId: string): number | undefined {
    if (entityId === kFakeVideoId) return this.info.revision;
    if (entityId === kRecorderId) return this.recorder.revision;
    if (entityId === kFakeVideoOutputId) return this.output.info().revision;
    return this.sources.get(entityId)?.revision ?? this.scenes.get(entityId)?.revision;
  }

  /**
   * 接続した UI へ、外部出力、映像の全体、ソース、シーン、映像のプロセスの状態を順に送る（hello の応答。
   * pa-engine と同じ順）。
   */
  sendAll(): void {
    this.emitRecorder();
    this.output.send();
    this.emit({ type: "video_updated", video: this.info });
    for (const id of this.info.source_ids) {
      const s = this.sources.get(id);
      if (s !== undefined) this.emit({ type: "video_source_updated", source: s });
    }
    for (const id of this.info.scene_ids) {
      const s = this.scenes.get(id);
      if (s !== undefined) this.emit({ type: "video_scene_updated", scene: s });
    }
    this.emit({ type: "video_process_updated", state: this.process });
  }

  /**
   * 映像のコマンドを適用する。revision の確かめは呼び出し側が済ませている。
   * @param command コマンド
   * @returns 適用した後の revision か、拒否の理由
   */
  apply(command: VideoCommand): VideoChange {
    const id = command.entity_id;
    const onVideo = id === kFakeVideoId;
    switch (command.type) {
      case "add_video_source":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        return this.addSource(command.source_id, command.config);
      case "set_video_source":
        return this.setSource(id, command.config);
      case "remove_video_source":
        return this.removeSource(id);
      case "add_video_scene":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        return this.addScene(command.scene_id, command.config);
      case "set_video_scene":
        return this.setScene(id, command.config);
      case "remove_video_scene":
        return this.removeScene(id);
      case "set_program_scene":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        return this.setProgram(command.scene_id);
      case "set_video_canvas":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        return this.setCanvas(command.canvas);
      case "set_video_recording":
        if (id !== kRecorderId) return { ok: false, error: "INVALID_STATE" };
        return this.setRecording(command.recording);
      case "set_video_preview":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        this.preview = command.enabled;
        // プレビューを作るのは映像のプロセスなので、購読したら起動する。
        if (command.enabled) this.ensureStarted();
        return { ok: true, revision: this.info.revision };
      case "restart_video_process":
        if (!onVideo) return { ok: false, error: "INVALID_STATE" };
        if (this.process === "FAILED" || this.process === "STOPPED") this.start();
        return { ok: true, revision: this.info.revision };
    }
  }

  /**
   * レイヤーのドラッグを適用する。古い seq、ないレイヤー、規則に合わない配置は何も返さずに捨てる。
   * @param command ドラッグ
   * @param ack ACK を返すか（ACK が来ないときの画面を確かめるため、返さないこともできる）
   */
  setLayerGeometry(command: SetVideoLayerGeometryCommand, ack: boolean): void {
    const scene = this.sceneOfLayer(command.entity_id);
    if (scene === undefined || !isValidGeometry(command.geometry)) return;
    const key = `${command.origin}/${command.entity_id}`;
    if ((this.geometrySeq.get(key) ?? 0) >= command.seq) return;
    this.geometrySeq.set(key, command.seq);
    // ドラッグは revision を進めない（ドラッグ中のシーンの編集を REVISION_CONFLICT で弾かないため）。
    const layers = scene.config.layers.map((l) =>
      l.layer_id === command.entity_id ? { ...l, geometry: command.geometry } : l,
    );
    this.putScene({ ...scene, config: { ...scene.config, layers } });
    if (!ack) return;
    this.emit({
      type: "video_layer_geometry_ack",
      entity_id: command.entity_id,
      seq: command.seq,
      applied_revision: scene.revision,
      origin: command.origin,
    });
  }

  /**
   * 時間の経過を進める。購読していて映像のプロセスが動いていれば、プレビューを送る。
   * @param intervalMs 経過した時間（ms）
   */
  tick(intervalMs: number): void {
    if (!this.preview || this.process !== "RUNNING") return;
    this.sincePreviewMs += intervalMs;
    if (this.sincePreviewMs < kPreviewIntervalMs) return;
    this.sincePreviewMs = 0;
    void this.sendPreview();
  }

  /** エンジンの再起動を再現する。番組は保存した値のまま残り、映像のプロセスとプレビューの購読はなくなる。 */
  restartEngine(): void {
    this.process = "STOPPED";
    this.preview = false;
    this.geometrySeq.clear();
    this.output.restart();
    for (const s of this.sources.values())
      this.sources.set(s.entity_id, { ...s, status: "PENDING" });
  }

  /** ソースの対象を見失ったことを再現する。ほかの対象へは切り替えず、通知を出す。 */
  simulateSourceLost(sourceId: string): void {
    const s = this.sources.get(sourceId);
    if (s === undefined || s.status === "LOST") return;
    // 取り込みの状態は観測値なので revision を進めない。
    this.putSource({ ...s, status: "LOST" });
    this.emit({
      type: "notice",
      severity: "warning",
      code: "video_source_lost",
      params: { name: s.config.name === "" ? sourceId : s.config.name },
    });
  }

  /** 映像のプロセスが繰り返し落ちて、自動の再起動の上限を超えたことを再現する。音声は止めない。 */
  simulateProcessFailed(): void {
    this.setProcess("FAILED");
    this.emit({ type: "notice", severity: "warning", code: "video_process_failed", params: {} });
    // 送っていた外部出力も止まる。
    this.output.processFailed();
    if (this.recorder.state === "RECORDING") this.failRecording("PROCESS_FAILED");
  }

  private seedDemo(): void {
    const sources = [
      source("src-display", {
        name: "メイン画面",
        kind: "DISPLAY",
        display_device: "\\\\.\\DISPLAY1",
      }),
      source("src-slides", {
        name: "発表資料",
        kind: "WINDOW",
        window_executable: "POWERPNT.EXE",
        window_title: "発表資料.pptx",
      }),
      source("src-logo", { name: "ロゴ", kind: "STILL_IMAGE", path: "images/logo.png" }),
    ];
    for (const s of sources) this.sources.set(s.entity_id, s);
    const scenes: VideoScene[] = [
      {
        entity_id: "scene-main",
        revision: 1,
        config: {
          name: "メイン",
          layers: [
            { layer_id: "layer-main-display", source_id: "src-display", geometry: geometry() },
            {
              layer_id: "layer-main-logo",
              source_id: "src-logo",
              geometry: geometry({ x: 0.82, y: 0.04, width: 0.14, height: 0.14, opacity: 0.8 }),
            },
          ],
        },
      },
      {
        entity_id: "scene-slides",
        revision: 1,
        config: {
          name: "資料",
          layers: [
            { layer_id: "layer-slides", source_id: "src-slides", geometry: geometry() },
            {
              layer_id: "layer-slides-display",
              source_id: "src-display",
              geometry: geometry({ x: 0.7, y: 0.66, width: 0.28, height: 0.3 }),
            },
          ],
        },
      },
    ];
    for (const s of scenes) this.scenes.set(s.entity_id, s);
    // 番組のシーンは保存した値から戻る。映像のプロセスは必要になるまで起動しない。
    this.info = {
      ...this.info,
      program_scene_id: "scene-main",
      source_ids: sources.map((s) => s.entity_id),
      scene_ids: scenes.map((s) => s.entity_id),
    };
  }

  private addSource(id: string, config: VideoSourceConfig): VideoChange {
    if (
      !id.startsWith("src-") ||
      id.length <= 4 ||
      this.sources.has(id) ||
      !isValidSource(config)
    ) {
      return { ok: false, error: "INVALID_STATE" };
    }
    if (this.sources.size >= kMaxSources) return { ok: false, error: "INVALID_STATE" };
    this.putSource(source(id, config));
    this.bumpVideo({ source_ids: [...this.info.source_ids, id] });
    if (this.process === "RUNNING") this.findSourcesLater();
    return { ok: true, revision: this.info.revision };
  }

  private setSource(id: string, config: VideoSourceConfig): VideoChange {
    const current = this.sources.get(id);
    if (current === undefined) return { ok: false, error: "NOT_FOUND" };
    if (!isValidSource(config)) return { ok: false, error: "INVALID_STATE" };
    // 別の対象を選び直したら、前の対象での状態（LOST など）は当てはまらないので探し直す。
    this.putSource({ ...current, revision: current.revision + 1, config, status: "PENDING" });
    if (this.process === "RUNNING") this.findSourcesLater();
    return { ok: true, revision: current.revision + 1 };
  }

  private removeSource(id: string): VideoChange {
    const current = this.sources.get(id);
    if (current === undefined) return { ok: false, error: "NOT_FOUND" };
    this.sources.delete(id);
    this.emit({ type: "video_source_removed", entity_id: id });
    // 削除したソースを描くレイヤーは、すべてのシーンから取り除く。
    for (const scene of this.scenes.values()) {
      const layers = scene.config.layers.filter((l) => l.source_id !== id);
      if (layers.length !== scene.config.layers.length) {
        this.putScene({
          ...scene,
          revision: scene.revision + 1,
          config: { ...scene.config, layers },
        });
      }
    }
    this.bumpVideo({ source_ids: this.info.source_ids.filter((s) => s !== id) });
    return { ok: true, revision: current.revision };
  }

  private checkScene(id: string, config: VideoSceneConfig): boolean {
    if (config.layers.length > kMaxLayers) return false;
    const ids = new Set<string>();
    for (const layer of config.layers) {
      const owner = this.sceneOfLayer(layer.layer_id);
      if (
        !layer.layer_id.startsWith("layer-") ||
        ids.has(layer.layer_id) ||
        (owner !== undefined && owner.entity_id !== id) ||
        !this.sources.has(layer.source_id) ||
        !isValidGeometry(layer.geometry)
      ) {
        return false;
      }
      ids.add(layer.layer_id);
    }
    return true;
  }

  private addScene(id: string, config: VideoSceneConfig): VideoChange {
    if (!id.startsWith("scene-") || id.length <= 6 || this.scenes.has(id)) {
      return { ok: false, error: "INVALID_STATE" };
    }
    if (!this.checkScene(id, config) || this.scenes.size >= kMaxScenes) {
      return { ok: false, error: "INVALID_STATE" };
    }
    this.putScene({ entity_id: id, revision: 1, config });
    this.bumpVideo({ scene_ids: [...this.info.scene_ids, id] });
    return { ok: true, revision: this.info.revision };
  }

  private setScene(id: string, config: VideoSceneConfig): VideoChange {
    const current = this.scenes.get(id);
    if (current === undefined) return { ok: false, error: "NOT_FOUND" };
    if (!this.checkScene(id, config)) return { ok: false, error: "INVALID_STATE" };
    if (JSON.stringify(current.config) === JSON.stringify(config)) {
      return { ok: true, revision: current.revision };
    }
    this.putScene({ ...current, revision: current.revision + 1, config });
    return { ok: true, revision: current.revision + 1 };
  }

  private removeScene(id: string): VideoChange {
    const current = this.scenes.get(id);
    if (current === undefined) return { ok: false, error: "NOT_FOUND" };
    // 番組に出ているシーンは消せない（先に別のシーンへ切り替える）。
    if (this.info.program_scene_id === id) return { ok: false, error: "INVALID_STATE" };
    this.scenes.delete(id);
    this.emit({ type: "video_scene_removed", entity_id: id });
    this.bumpVideo({ scene_ids: this.info.scene_ids.filter((s) => s !== id) });
    return { ok: true, revision: current.revision };
  }

  private setProgram(sceneId: string | null): VideoChange {
    if (sceneId !== null && !this.scenes.has(sceneId)) return { ok: false, error: "NOT_FOUND" };
    if (this.info.program_scene_id !== sceneId) this.bumpVideo({ program_scene_id: sceneId });
    // 番組のシーンを描くのは映像のプロセスなので、ここで起動する。黒い画面に戻すだけなら起動しない。
    if (sceneId !== null) this.ensureStarted();
    return { ok: true, revision: this.info.revision };
  }

  /** 録画中のディスク不足を再現する。 */
  simulateRecordingDiskFull(): void {
    if (this.recorder.state === "RECORDING") this.failRecording("DISK_FULL");
  }

  private emitRecorder(): void {
    this.emit({ type: "video_recorder_updated", recorder: this.recorder });
  }

  private updateRecorder(change: Partial<VideoRecorder>): void {
    this.recorder = { ...this.recorder, ...change, revision: this.recorder.revision + 1 };
    this.emitRecorder();
  }

  private failRecording(
    result: Extract<VideoRecorderResult, "DISK_FULL" | "PROCESS_FAILED">,
  ): void {
    this.updateRecorder({ state: "STOPPED", last_result: result });
    this.emit({
      type: "notice",
      severity: "warning",
      code: result === "DISK_FULL" ? "video_recording_disk_full" : "video_recording_process_failed",
      params: this.recorder.take === null ? {} : { take: this.recorder.take },
    });
  }

  private setRecording(recording: boolean): VideoChange {
    if (recording !== (this.recorder.state === "RECORDING")) {
      if (!recording) {
        this.updateRecorder({ state: "STOPPED" });
        const stoppedRevision = this.recorder.revision;
        this.timers.setTimeout(() => {
          if (this.recorder.revision === stoppedRevision)
            this.updateRecorder({ last_result: "OK" });
        }, 1);
      } else if (this.process === "FAILED") {
        this.recorder = { ...this.recorder, take: null };
        this.failRecording("PROCESS_FAILED");
      } else {
        this.ensureStarted();
        this.updateRecorder({
          state: "RECORDING",
          take: `take-${++this.takeNumber}`,
          last_result: null,
        });
      }
    }
    return { ok: true, revision: this.recorder.revision };
  }

  private setCanvas(canvas: VideoCanvas): VideoChange {
    const supported =
      ((canvas.width === 1920 && canvas.height === 1080) ||
        (canvas.width === 1280 && canvas.height === 720)) &&
      (canvas.fps === 30 || canvas.fps === 60);
    if (!supported) return { ok: false, error: "INVALID_STATE" };
    // 外部出力の接続中と送信中は、受信側が受け取っている解像度を途中で変えないよう断る。
    if (this.output.active() || this.recorder.state === "RECORDING")
      return { ok: false, error: "INVALID_STATE" };
    const c = this.info.canvas;
    if (c.width !== canvas.width || c.height !== canvas.height || c.fps !== canvas.fps) {
      this.bumpVideo({ canvas });
    }
    return { ok: true, revision: this.info.revision };
  }

  private ensureStarted(): void {
    if (this.process === "STOPPED") this.start();
  }

  /** 止まっていれば映像のプロセスを起動し、起動中か動いていれば true（自動の再起動を使い切っていれば false）。 */
  private ensureProcess(): boolean {
    this.ensureStarted();
    return this.process !== "FAILED";
  }

  private start(): void {
    this.setProcess("STARTING");
    this.timers.setTimeout(() => {
      if (this.process !== "STARTING") return;
      this.setProcess("RUNNING");
      // 起動したプロセスはすべてのソースを探し直す。
      for (const s of this.sources.values()) {
        if (s.status !== "ACTIVE") this.putSource({ ...s, status: "ACTIVE" });
      }
    }, kStartDelayMs);
  }

  /** 動いている映像のプロセスが、探しているソースを見つけたことを再現する。 */
  private findSourcesLater(): void {
    this.timers.setTimeout(() => {
      if (this.process !== "RUNNING") return;
      for (const s of this.sources.values()) {
        if (s.status === "PENDING") this.putSource({ ...s, status: "ACTIVE" });
      }
    }, kStartDelayMs);
  }

  private setProcess(state: VideoProcessState): void {
    this.process = state;
    this.emit({ type: "video_process_updated", state });
  }

  private bumpVideo(patch: Partial<VideoInfo>): void {
    this.info = { ...this.info, ...patch, revision: this.info.revision + 1 };
    this.emit({ type: "video_updated", video: this.info });
  }

  private putSource(s: VideoSource): void {
    this.sources.set(s.entity_id, s);
    this.emit({ type: "video_source_updated", source: s });
  }

  private putScene(s: VideoScene): void {
    this.scenes.set(s.entity_id, s);
    this.emit({ type: "video_scene_updated", scene: s });
  }

  private sceneOfLayer(layerId: string): VideoScene | undefined {
    for (const scene of this.scenes.values()) {
      if (scene.config.layers.some((l) => l.layer_id === layerId)) return scene;
    }
    return undefined;
  }

  private async sendPreview(): Promise<void> {
    const serial = ++this.previewSerial;
    const jpeg = (await this.renderPreview(serial)) ?? kBlackJpeg;
    if (this.preview && this.process === "RUNNING") this.emit({ type: "video_preview", jpeg });
  }

  /** 番組のシーンのレイヤーを枠と名前で描いた JPEG を作る。作れない環境では undefined。 */
  private async renderPreview(serial: number): Promise<string | undefined> {
    if (typeof OffscreenCanvas === "undefined") return undefined;
    const canvas = new OffscreenCanvas(kPreviewWidth, kPreviewHeight);
    const g = canvas.getContext("2d");
    if (g === null) return undefined;
    g.fillStyle = "#000";
    g.fillRect(0, 0, kPreviewWidth, kPreviewHeight);
    const programId = this.info.program_scene_id;
    const scene = programId === null ? undefined : this.scenes.get(programId);
    const hues = [210, 30, 140, 280, 0, 90];
    scene?.config.layers.forEach((layer, index) => {
      const s = this.sources.get(layer.source_id);
      // 見失ったソースのレイヤーは何も描かない（透明）。
      if (s === undefined || s.status !== "ACTIVE") return;
      const x = layer.geometry.x * kPreviewWidth;
      const y = layer.geometry.y * kPreviewHeight;
      const w = layer.geometry.width * kPreviewWidth;
      const h = layer.geometry.height * kPreviewHeight;
      g.globalAlpha = layer.geometry.opacity;
      g.fillStyle = `hsl(${hues[index % hues.length]} 45% 35%)`;
      g.fillRect(x, y, w, h);
      g.fillStyle = "#fff";
      g.font = "14px sans-serif";
      g.fillText(s.config.name || s.entity_id, x + 6, y + 18);
      g.globalAlpha = 1;
    });
    // 動いていることが分かるよう、右下に通し番号を描く。
    g.fillStyle = "#fff";
    g.font = "12px monospace";
    g.fillText(String(serial), kPreviewWidth - 48, kPreviewHeight - 8);
    const blob = await canvas.convertToBlob({ type: "image/jpeg", quality: 0.7 });
    const bytes = new Uint8Array(await blob.arrayBuffer());
    let binary = "";
    for (const b of bytes) binary += String.fromCharCode(b);
    return btoa(binary);
  }
}
