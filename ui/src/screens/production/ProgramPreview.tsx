// SPDX-License-Identifier: AGPL-3.0-only
// 番組の映像のプレビュー（Container）。エンジンから最大 10 fps で届く縮小画像（video_preview）を Canvas に
// 描く（docs/adr/0046-video-architecture.md）。高頻度の描画なので、ストアにも DOM にも置かず、届いた画像を
// そのまま Canvas に描く（AGENTS.md 第 12 節）。画像の読み込みが追いつかないときは、最新の 1 枚だけを残して
// 古いものを捨てる。
// 購読（set_video_preview）は画面が受け持つ（use-preview-subscription）。

import { useEffect, useRef, useState } from "preact/hooks";
import { t } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import type { VideoProcessState } from "../../ipc/messages";
import { decodePreviewJpeg, toPreviewBitmap } from "./preview-image";

/** プレビューの大きさ（px）。エンジンの kPreviewSize と同じ 480×270。 */
export const kPreviewWidth = 480;
export const kPreviewHeight = 270;

/** プレビューの props。 */
export interface ProgramPreviewProps {
  client: EngineClient;
  /** 映像のプロセスの状態。動いていなければ、プレビューの代わりに理由を示す。 */
  process: VideoProcessState | null;
}

/** 番組の映像のプレビュー。 */
export function ProgramPreview({ client, process }: ProgramPreviewProps) {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  // 1 枚目が届いたかだけを状態にする（届いた後は再描画しない）。
  const [received, setReceived] = useState(false);

  useEffect(() => {
    let decoding = false;
    let next: string | undefined;
    let disposed = false;
    const draw = async (jpeg: string): Promise<void> => {
      decoding = true;
      const bytes = decodePreviewJpeg(jpeg);
      const bitmap = bytes === undefined ? undefined : await toPreviewBitmap(bytes);
      if (bitmap !== undefined && !disposed) {
        canvasRef.current?.getContext("2d")?.drawImage(bitmap, 0, 0, kPreviewWidth, kPreviewHeight);
        bitmap.close();
      }
      decoding = false;
      const pending = next;
      next = undefined;
      if (pending !== undefined && !disposed) void draw(pending);
    };
    const unsubscribe = client.subscribe((message) => {
      if (message.type !== "video_preview") return;
      setReceived(true);
      if (decoding) {
        // 読み込み中に届いた分は最新の 1 枚だけを残す。
        next = message.jpeg;
        return;
      }
      void draw(message.jpeg);
    });
    return () => {
      disposed = true;
      unsubscribe();
    };
  }, [client]);

  const status = statusText(process, received);
  return (
    <figure class="program-preview">
      <figcaption class="program-preview__title">{t("production.preview")}</figcaption>
      <div class="program-preview__frame">
        <canvas
          ref={canvasRef}
          class="program-preview__canvas"
          width={kPreviewWidth}
          height={kPreviewHeight}
          aria-label={t("production.preview")}
        />
        {status !== null && (
          <p class="program-preview__status" role="status">
            {status}
          </p>
        )}
      </div>
    </figure>
  );
}

/** プレビューの代わりに示す文言。プレビューを描いているときは null。 */
function statusText(process: VideoProcessState | null, received: boolean): string | null {
  switch (process) {
    case null:
    case "STOPPED":
    case "STARTING":
      return t("production.preview_starting");
    case "FAILED":
      return t("production.preview_failed");
    case "RUNNING":
      return received ? null : t("production.preview_waiting");
  }
}
