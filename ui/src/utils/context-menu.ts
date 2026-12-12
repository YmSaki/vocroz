// SPDX-License-Identifier: AGPL-3.0-only
// WebView の既定のコンテキストメニューを抑える。
// 既定のメニューには「戻る」「再読み込み」「名前を付けて保存」「印刷」などがあり、本番中の誤操作で
// 画面を読み込み直したり、操作卓と関係のない画面を開いたりできてしまうため。
// 入力欄だけは、招待コードなどの貼り付けに使うので既定のメニューを残す。

/** 既定のメニューを残す要素。テキストの切り取り、コピー、貼り付けに使う。 */
const kEditableSelector = "input, textarea, [contenteditable]:not([contenteditable='false'])";

/**
 * 入力欄の外での右クリックで、既定のコンテキストメニューを開かせない。
 * 製品のビルドでは、JUCE が DevTools を無効にしているので、入力欄のメニューにも「検査」は出ない。
 * @param target リスナーを付ける先（通常は document）。
 * @return リスナーを外す関数。
 */
export function suppressDefaultContextMenu(
  target: Pick<Document, "addEventListener" | "removeEventListener">,
): () => void {
  const listener = (event: Event): void => {
    const element = event.target instanceof Element ? event.target : null;
    if (element?.closest(kEditableSelector) != null) return;
    event.preventDefault();
  };
  target.addEventListener("contextmenu", listener);
  return () => target.removeEventListener("contextmenu", listener);
}
