// SPDX-License-Identifier: AGPL-3.0-only
// 「このアプリについて」のパネル（Presentational Component）。
// バージョン、VOCROZ のライセンス（AGPL-3.0）、対応するソースの入手先、同梱した第三者の
// ソフトウェアのライセンス文を表示する（docs/adr/0062-third-party-notices-and-release.md）。
// 本番中も開いたまま操作を続けられるよう、通知履歴と同じ非モーダルのパネルにする。
// WebView の中でリンクを開くと埋め込んだ UI から離れてしまうので、URL は選択してコピーできる
// 読み取り専用の欄に出す。

import { t } from "../../i18n/i18n";
import "./AboutPanel.css";

/** 第三者のライセンス文の読み込みの状態。 */
export type NoticesState =
  { status: "loading" } | { status: "loaded"; text: string } | { status: "failed" };

/** 「このアプリについて」のパネルの props。 */
export interface AboutPanelProps {
  /** 製品のバージョン。ブラウザでの開発時など、分からなければ undefined。 */
  version: string | undefined;
  /** AGPL の対応するソースの入手先。 */
  sourceUrl: string | undefined;
  /** 実行ファイルを作ったソースのリビジョン。分からなければ undefined。 */
  sourceRevision: string | undefined;
  /** 第三者のライセンス文。 */
  notices: NoticesState;
  /** 閉じるボタンが押されたとき。 */
  onClose: () => void;
}

/** パネルの幅（px）。ライセンス文の 80 桁の行が折り返しすぎない幅にする。トーストを避けるのにも使う。 */
export const kAboutPanelWidthPx = 480;

/** 「このアプリについて」のパネル。 */
export function AboutPanel({
  version,
  sourceUrl,
  sourceRevision,
  notices,
  onClose,
}: AboutPanelProps) {
  const unknown = t("about.unknown");
  return (
    <aside
      class="about-panel"
      style={{ width: `${kAboutPanelWidthPx}px` }}
      aria-label={t("about.title")}
    >
      <header class="about-panel__header">
        <h2>{t("about.title")}</h2>
        <button type="button" class="about-panel__close" onClick={onClose}>
          {t("common.close")}
        </button>
      </header>
      <div class="about-panel__body">
        <dl class="about-panel__facts">
          <dt>{t("about.version")}</dt>
          <dd>{version ?? unknown}</dd>
          <dt>{t("about.license")}</dt>
          <dd>{t("about.license_text")}</dd>
          <dt>{t("about.source")}</dt>
          <dd>
            <input
              class="about-panel__url"
              type="text"
              readOnly
              aria-label={t("about.source")}
              value={sourceUrl ?? unknown}
              onFocus={(event) => event.currentTarget.select()}
            />
            <p class="about-panel__hint">{t("about.source_hint")}</p>
          </dd>
          {sourceRevision !== undefined ? (
            <>
              <dt>{t("about.revision")}</dt>
              <dd class="about-panel__revision">{sourceRevision}</dd>
            </>
          ) : null}
        </dl>
        <h3>{t("about.third_party")}</h3>
        {notices.status === "loaded" ? (
          <pre class="about-panel__notices" tabIndex={0} aria-label={t("about.third_party")}>
            {notices.text}
          </pre>
        ) : (
          <p class="about-panel__status" role={notices.status === "failed" ? "alert" : "status"}>
            {notices.status === "failed" ? t("about.notices_failed") : t("about.notices_loading")}
          </p>
        )}
      </div>
    </aside>
  );
}
