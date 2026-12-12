// SPDX-License-Identifier: AGPL-3.0-only
// 映像のソースを足す、または取り込む対象を選び直す入力欄。
// 対象は保存できる識別子（静止画はメディアフォルダからの相対パス、ウィンドウは実行ファイル名とタイトル、
// 画面はモニターのデバイス名）で入力する。取り込める対象の一覧から選ぶ機能は開発中。
// 入力中の値は送るまでこの欄だけが持ち、送った後の表示はエンジンから届く状態で変わる。

import { useState } from "preact/hooks";
import { PlannedButton } from "../../components/planned-button/PlannedButton";
import { t } from "../../i18n/i18n";
import type { VideoSourceConfig, VideoSourceKind } from "../../ipc/messages";
import {
  emptySourceConfig,
  isSourceConfigComplete,
  normalizeSourceConfig,
} from "./production-edit";

const kKinds: readonly VideoSourceKind[] = ["DISPLAY", "WINDOW", "STILL_IMAGE"];

/** ソースの入力欄の props。 */
export interface SourceFormProps {
  /** 選び直すときの今の設定。足すときは undefined。 */
  initial: VideoSourceConfig | undefined;
  pending: boolean;
  onSubmit: (config: VideoSourceConfig) => void;
  onCancel: () => void;
  /** 一覧から選ぶ（開発中）が押されたとき。 */
  onPickPlanned: () => void;
}

/** ソースの入力欄。 */
export function SourceForm({
  initial,
  pending,
  onSubmit,
  onCancel,
  onPickPlanned,
}: SourceFormProps) {
  const [config, setConfig] = useState<VideoSourceConfig>(initial ?? emptySourceConfig("DISPLAY"));
  const normalized = normalizeSourceConfig(config);
  const complete = isSourceConfigComplete(normalized);
  const set = (patch: Partial<VideoSourceConfig>) => setConfig((c) => ({ ...c, ...patch }));
  const text = (key: "name" | "path" | "window_executable" | "window_title" | "display_device") => (
    <label class="production-field">
      <span>{t(`production.source_field.${key}`)}</span>
      <input
        type="text"
        value={config[key]}
        onInput={(e) => set({ [key]: e.currentTarget.value })}
      />
    </label>
  );

  return (
    <form
      class="source-form"
      aria-label={t(initial === undefined ? "production.source_add" : "production.source_edit")}
      onSubmit={(e) => {
        e.preventDefault();
        if (complete && !pending) onSubmit(normalized);
      }}
    >
      <label class="production-field">
        <span>{t("production.source_kind")}</span>
        <select
          value={config.kind}
          onChange={(e) => set({ kind: e.currentTarget.value as VideoSourceKind })}
        >
          {kKinds.map((kind) => (
            <option key={kind} value={kind}>
              {t(`production.kind.${kind}`)}
            </option>
          ))}
        </select>
      </label>
      {text("name")}
      {config.kind === "STILL_IMAGE" && text("path")}
      {config.kind === "WINDOW" && text("window_executable")}
      {config.kind === "WINDOW" && text("window_title")}
      {config.kind === "DISPLAY" && text("display_device")}
      {config.kind !== "STILL_IMAGE" && (
        <label class="production-check">
          <input
            type="checkbox"
            checked={config.capture_cursor}
            onChange={(e) => set({ capture_cursor: e.currentTarget.checked })}
          />
          {t("production.source_field.capture_cursor")}
        </label>
      )}
      <p class="production-hint">{t(`production.source_hint.${config.kind}`)}</p>
      <div class="source-form__actions">
        <PlannedButton
          text={t("production.pick_target")}
          title={t("feature.planned_hint")}
          onClick={onPickPlanned}
        />
        <button type="button" onClick={onCancel}>
          {t("common.cancel")}
        </button>
        <button type="submit" disabled={!complete || pending}>
          {t(
            initial === undefined
              ? "production.source_add_submit"
              : "production.source_edit_submit",
          )}
        </button>
      </div>
    </form>
  );
}
