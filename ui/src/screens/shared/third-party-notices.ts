// SPDX-License-Identifier: AGPL-3.0-only
// 第三者のライセンス文（licenses/THIRD-PARTY-NOTICES.txt）を「このアプリについて」で表示するための読み込み。
// ファイルはリポジトリで一覧から生成してコミットしたもので、インストーラーに同梱するものと同じ
// （docs/adr/0062-third-party-notices-and-release.md）。60 KB ほどあるので、起動時の読み込みを
// 増やさないよう別のチャンクにし、パネルを初めて開いたときに読む。

import { useEffect, useState } from "preact/hooks";
import type { NoticesState } from "../../components/about-panel/AboutPanel";

/** ライセンス文を読む。ビルドの成果物では埋め込んだ別のチャンクから読む。 */
export async function loadThirdPartyNotices(): Promise<string> {
  const module = await import("../../../../licenses/THIRD-PARTY-NOTICES.txt?raw");
  return module.default;
}

/**
 * パネルが開いている間、ライセンス文の読み込みの状態を返す。一度読んだら閉じても保持する。
 * @param open パネルが開いているか
 * @param load 読み込み。テストで差し替えられるようにする
 */
export function useThirdPartyNotices(
  open: boolean,
  load: () => Promise<string> = loadThirdPartyNotices,
): NoticesState {
  const [state, setState] = useState<NoticesState>({ status: "loading" });
  const needsLoad = open && state.status !== "loaded";
  useEffect(() => {
    if (!needsLoad) return undefined;
    let active = true;
    setState({ status: "loading" });
    load().then(
      (text) => {
        if (active) setState({ status: "loaded", text });
      },
      () => {
        if (active) setState({ status: "failed" });
      },
    );
    return () => {
      active = false;
    };
  }, [needsLoad, load]);
  return state;
}
