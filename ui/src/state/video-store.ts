// SPDX-License-Identifier: AGPL-3.0-only
// 映像（Production Editor）の状態を保持するストア（docs/adr/0046-video-architecture.md）。
// 映像の全体、ソース、シーンはスナップショットに入らず、接続時と変更時に 1 つずつのイベントで届くので、
// ミキサーのストアとは分けて持つ。届いた値をそのまま保持するだけで、状態を導出しない（エンジン主権）。
// プレビューの縮小画像は高頻度の観測値なので、ここには置かず画面が直接 Canvas に描く。

import type {
  EngineToUiMessage,
  VideoInfo,
  VideoOutput,
  VideoProcessState,
  VideoRecorder,
  VideoScene,
  VideoSource,
} from "../ipc/messages";
import { Store } from "./store";

/** 映像の状態。 */
export interface VideoState {
  /** 映像の全体。届くまでは null。 */
  video: VideoInfo | null;
  /** ソース（entity_id ごと）。並び順は video.source_ids。 */
  sources: ReadonlyMap<string, VideoSource>;
  /** シーン（entity_id ごと）。並び順は video.scene_ids。 */
  scenes: ReadonlyMap<string, VideoScene>;
  /** 映像のプロセスの状態。届くまでは null。 */
  process: VideoProcessState | null;
  /** 映像の外部出力（SRT）。届くまでは null。 */
  output: VideoOutput | null;
  /** 番組の録画。届くまでは null。 */
  recorder: VideoRecorder | null;
}

/** 何も届いていない状態。 */
export const kEmptyVideoState: VideoState = {
  video: null,
  sources: new Map(),
  scenes: new Map(),
  process: null,
  output: null,
  recorder: null,
};

/** 映像の状態のストア。 */
export class VideoStore extends Store<VideoState> {
  constructor() {
    super(kEmptyVideoState);
  }

  /**
   * エンジンからのメッセージを取り込む。映像に関係しないメッセージは無視する。
   * @param message エンジン（か UI ホスト）からのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    const current = this.get();
    switch (message.type) {
      // スナップショットの直後に映像の全体、ソース、シーンが届き直すので、前の値を捨てて待つ。
      // 接続していない間に消えたソースやシーンを残さないため。エンジンを失ったときも同じ。
      case "mixer_snapshot":
      case "engine_lost":
        this.set(kEmptyVideoState);
        return;
      case "video_updated":
        this.set({ ...current, video: message.video });
        return;
      case "video_source_updated":
        this.set({
          ...current,
          sources: withEntry(current.sources, message.source.entity_id, message.source),
        });
        return;
      case "video_source_removed":
        this.set({ ...current, sources: withoutEntry(current.sources, message.entity_id) });
        return;
      case "video_scene_updated":
        this.set({
          ...current,
          scenes: withEntry(current.scenes, message.scene.entity_id, message.scene),
        });
        return;
      case "video_scene_removed":
        this.set({ ...current, scenes: withoutEntry(current.scenes, message.entity_id) });
        return;
      case "video_process_updated":
        this.set({ ...current, process: message.state });
        return;
      case "video_recorder_updated":
        this.set({ ...current, recorder: message.recorder });
        return;
      case "video_output_updated":
        this.set({ ...current, output: message.output });
        return;
      case "client_snapshot":
      case "session_updated":
      case "channel_updated":
      case "channel_removed":
      case "master_updated":
      case "pending_updated":
      case "client_updated":
      case "routing_updated":
      case "route_level_updated":
      case "external_output_updated":
      case "plugins_updated":
      case "plugin_catalog_page":
      case "recorder_updated":
      case "media_player_updated":
      case "media_library_updated":
      // ドラッグの適用は、続いて届く video_scene_updated で表示に出る。
      case "video_layer_geometry_ack":
      case "update_updated":
      case "diagnostics_updated":
      case "ack":
      case "reject":
      case "gain_ack":
      case "meters":
      case "link_stats":
      case "notice":
      case "invite_received":
      case "video_preview":
        return;
    }
  }
}

function withEntry<T>(map: ReadonlyMap<string, T>, key: string, value: T): ReadonlyMap<string, T> {
  const next = new Map(map);
  next.set(key, value);
  return next;
}

function withoutEntry<T>(map: ReadonlyMap<string, T>, key: string): ReadonlyMap<string, T> {
  if (!map.has(key)) return map;
  const next = new Map(map);
  next.delete(key);
  return next;
}
