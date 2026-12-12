// SPDX-License-Identifier: AGPL-3.0-only
// 映像のソースの一覧（Production Editor の区画）。ソースの状態（映っている、見失った など）を示し、
// 編集中のシーンへの追加、取り込む対象の選び直し、削除を受け付ける。
// LOST のソースはほかの対象へ暗黙に切り替えない。選び直すまで見失ったままであることを示す。

import { t } from "../../i18n/i18n";
import type { VideoSource } from "../../ipc/messages";

/** ソースの一覧の props。 */
export interface SourcePanelProps {
  sources: readonly VideoSource[];
  /** 編集中のシーンに足せるか（シーンがない、レイヤーが上限のときは足せない）。 */
  canAddToScene: boolean;
  /** これ以上ソースを足せない（上限）。 */
  full: boolean;
  isPending: (sourceId: string) => boolean;
  onNew: () => void;
  onAddToScene: (sourceId: string) => void;
  onEdit: (sourceId: string) => void;
  onRemove: (sourceId: string) => void;
}

/** ソースの表示名。名前がなければ ID。 */
export function sourceLabel(source: VideoSource | undefined, fallback: string): string {
  if (source === undefined) return fallback;
  return source.config.name === "" ? source.entity_id : source.config.name;
}

/** ソースの一覧。 */
export function SourcePanel({
  sources,
  canAddToScene,
  full,
  isPending,
  onNew,
  onAddToScene,
  onEdit,
  onRemove,
}: SourcePanelProps) {
  return (
    <section class="production-panel" aria-label={t("production.sources")}>
      <header class="production-panel__header">
        <h2>{t("production.sources")}</h2>
        <button type="button" disabled={full} onClick={onNew}>
          {t("production.source_add")}
        </button>
      </header>
      {sources.length === 0 ? (
        <p class="production-empty">{t("production.no_sources")}</p>
      ) : (
        <ul class="production-list">
          {sources.map((source) => {
            const name = sourceLabel(source, source.entity_id);
            const pending = isPending(source.entity_id);
            const warning = source.status === "LOST" || source.status === "UNSUPPORTED";
            return (
              <li key={source.entity_id} class="production-list__item" aria-label={name}>
                <div class="production-list__main">
                  <span class="production-list__name">{name}</span>
                  <span class="production-list__sub">
                    {t(`production.kind.${source.config.kind}`)}
                  </span>
                  <span
                    class={`source-status source-status--${source.status.toLowerCase()}`}
                    role={warning ? "alert" : undefined}
                  >
                    {t(`production.source_status.${source.status}`)}
                  </span>
                </div>
                <div class="production-list__actions">
                  <button
                    type="button"
                    disabled={!canAddToScene}
                    aria-label={t("production.add_to_scene_named", { name })}
                    onClick={() => onAddToScene(source.entity_id)}
                  >
                    {t("production.add_to_scene")}
                  </button>
                  <button
                    type="button"
                    disabled={pending}
                    aria-label={t("production.source_edit_named", { name })}
                    onClick={() => onEdit(source.entity_id)}
                  >
                    {t("production.source_edit")}
                  </button>
                  <button
                    type="button"
                    disabled={pending}
                    aria-label={t("production.source_remove_named", { name })}
                    onClick={() => onRemove(source.entity_id)}
                  >
                    {t("production.remove")}
                  </button>
                </div>
              </li>
            );
          })}
        </ul>
      )}
    </section>
  );
}
