// SPDX-License-Identifier: AGPL-3.0-only
// エンジンの状態がまだないか、失われた間に画面全体に出す表示（Container）。
// 親機の各画面（ミキサー、ルーティング、メディア）で、スナップショットがないときに使う。
// エンジンが止まった後は、古い値を出さず、操作もできないことがはっきり分かるようにする
// （docs/adr/0052-engine-lost-and-unclean-exit.md）。

import { t } from "../../i18n/i18n";
import type { EngineLinkStore } from "../../state/engine-link-store";
import { useStore } from "../../state/use-store";

/** エンジンを待つ表示の props。 */
export interface EngineWaitingProps {
  engineLink: EngineLinkStore;
}

/** 接続中か、エンジンの停止と再接続中を表示する。 */
export function EngineWaiting({ engineLink }: EngineWaitingProps) {
  const link = useStore(engineLink);
  if (link === "lost") {
    return (
      <div class="screen-loading screen-loading--lost" role="alert">
        <p class="screen-loading__title">{t("common.engine_stopped")}</p>
        <p>{t("common.engine_reconnecting")}</p>
      </div>
    );
  }
  return (
    <div class="screen-loading" role="status">
      {t("common.connecting_engine")}
    </div>
  );
}
