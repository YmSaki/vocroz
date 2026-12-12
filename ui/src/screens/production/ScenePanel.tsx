// SPDX-License-Identifier: AGPL-3.0-only
// シーンの一覧（Production Editor の区画）。番組に出ているシーン（プログラム）を示し、編集するシーンの
// 選択、番組への切り替え、黒い画面への切り替え、追加と削除を受け付ける。
// 番組に出ていないシーンは編集しても番組に出ず、切り替えで一度に出る（スタジオモード）。

import { t } from "../../i18n/i18n";
import type { VideoScene } from "../../ipc/messages";

/** シーンの一覧の props。 */
export interface ScenePanelProps {
  scenes: readonly VideoScene[];
  programSceneId: string | null;
  editSceneId: string | null;
  /** 映像の全体へのコマンド（切り替え、追加）の応答を待っている。 */
  videoPending: boolean;
  /** これ以上シーンを足せない（上限）。 */
  full: boolean;
  isPending: (sceneId: string) => boolean;
  onEdit: (sceneId: string) => void;
  onProgram: (sceneId: string | null) => void;
  onAdd: () => void;
  onRemove: (sceneId: string) => void;
}

/** シーンの表示名。名前がなければ ID。 */
export function sceneLabel(scene: VideoScene): string {
  return scene.config.name === "" ? scene.entity_id : scene.config.name;
}

/** シーンの一覧。 */
export function ScenePanel({
  scenes,
  programSceneId,
  editSceneId,
  videoPending,
  full,
  isPending,
  onEdit,
  onProgram,
  onAdd,
  onRemove,
}: ScenePanelProps) {
  return (
    <section class="production-panel" aria-label={t("production.scenes")}>
      <header class="production-panel__header">
        <h2>{t("production.scenes")}</h2>
        <button type="button" disabled={full || videoPending} onClick={onAdd}>
          {t("production.scene_add")}
        </button>
      </header>
      <button
        type="button"
        class="production-black"
        aria-pressed={programSceneId === null}
        disabled={videoPending || programSceneId === null}
        onClick={() => onProgram(null)}
      >
        {t("production.program_black")}
      </button>
      {scenes.length === 0 ? (
        <p class="production-empty">{t("production.no_scenes")}</p>
      ) : (
        <ul class="production-list">
          {scenes.map((scene) => {
            const name = sceneLabel(scene);
            const onProgramNow = scene.entity_id === programSceneId;
            const editing = scene.entity_id === editSceneId;
            return (
              <li
                key={scene.entity_id}
                class={`production-list__item${editing ? " production-list__item--editing" : ""}`}
                aria-label={name}
              >
                <div class="production-list__main">
                  <button
                    type="button"
                    class="production-list__select"
                    aria-pressed={editing}
                    aria-label={t("production.scene_edit_named", { name })}
                    onClick={() => onEdit(scene.entity_id)}
                  >
                    {name}
                  </button>
                  {onProgramNow && <span class="program-badge">{t("production.on_program")}</span>}
                </div>
                <div class="production-list__actions">
                  <button
                    type="button"
                    class="production-take"
                    disabled={videoPending || onProgramNow}
                    aria-label={t("production.take_named", { name })}
                    onClick={() => onProgram(scene.entity_id)}
                  >
                    {t("production.take")}
                  </button>
                  <button
                    type="button"
                    // 番組に出ているシーンは消せない（先に別のシーンへ切り替える）。
                    disabled={onProgramNow || isPending(scene.entity_id)}
                    aria-label={t("production.scene_remove_named", { name })}
                    onClick={() => onRemove(scene.entity_id)}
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
