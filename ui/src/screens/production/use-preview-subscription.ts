// SPDX-License-Identifier: AGPL-3.0-only
// 番組のプレビュー（video_preview）を、Production Editor の画面が出ている間だけ購読するフック
// （docs/adr/0046-video-architecture.md）。
//
// エンジンは購読を UI の再接続でも外さないので、画面を出したら購読し、画面を片付けるときにやめる。
// 購読のコマンドは映像の全体の revision を要るので、映像の全体が届いてから送る。拒否されたり
// （ほかの窓の操作と重なった REVISION_CONFLICT など）応答がなかったりしたら、次に映像の全体が届いた
// ときに送り直す。エンジンを失ったら購読も失われたものとして、つながり直した後に送り直す。
// 別の窓で開いたときは、窓を閉じるボタン（ネイティブの枠）ではページが片付けを実行できないので、
// remote-pa が窓を閉じたときにやめる（apps/pa-desktop の PreviewSubscriptionGuard）。

import { useEffect, useRef } from "preact/hooks";
import type { EngineClient } from "../../ipc/engine-client";
import type { VideoInfo } from "../../ipc/messages";

/**
 * 画面が出ている間、プレビューを購読する。
 * @param client エンジンのクライアント
 * @param video 映像の全体。届くまでとエンジンを失った後は null
 */
export function usePreviewSubscription(client: EngineClient, video: VideoInfo | null): void {
  const subscribed = useRef(false);
  const inFlight = useRef(false);
  const mounted = useRef(true);
  const latest = useRef<VideoInfo | null>(video);
  latest.current = video;

  useEffect(() => {
    if (video === null) {
      // エンジンを失った。つながり直したエンジンは購読を知らないので、届き直したら送り直す。
      subscribed.current = false;
      return;
    }
    if (subscribed.current || inFlight.current) return;
    inFlight.current = true;
    void client
      .sendCommand(video.entity_id, video.revision, { type: "set_video_preview", enabled: true })
      .then((result) => {
        inFlight.current = false;
        if (!result.ok) return;
        subscribed.current = true;
        // 応答を待つ間に画面を片付けたら、ここでやめる。
        if (!mounted.current) release(client, latest.current);
      });
  }, [client, video?.entity_id, video?.revision, video === null]);

  useEffect(() => {
    mounted.current = true;
    return () => {
      mounted.current = false;
      if (subscribed.current) {
        subscribed.current = false;
        release(client, latest.current);
      }
    };
  }, [client]);
}

/** 購読をやめる。応答は待たない（画面はもうない）。 */
function release(client: EngineClient, video: VideoInfo | null): void {
  if (video === null) return;
  void client.sendCommand(video.entity_id, video.revision, {
    type: "set_video_preview",
    enabled: false,
  });
}
