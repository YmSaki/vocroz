// SPDX-License-Identifier: AGPL-3.0-only
// 既定のコンテキストメニューを、入力欄の外でだけ抑えることを確かめる。

import { afterEach, describe, expect, it } from "vitest";
import { suppressDefaultContextMenu } from "./context-menu";

function rightClick(element: Element): boolean {
  const event = new MouseEvent("contextmenu", { bubbles: true, cancelable: true });
  element.dispatchEvent(event);
  return event.defaultPrevented;
}

describe("suppressDefaultContextMenu", () => {
  let release: (() => void) | undefined;

  afterEach(() => {
    release?.();
    release = undefined;
    document.body.innerHTML = "";
  });

  it("入力欄の外では既定のメニューを抑える", () => {
    document.body.innerHTML = `<div id="strip"><button id="mute">M</button></div>`;
    release = suppressDefaultContextMenu(document);
    expect(rightClick(document.getElementById("strip")!)).toBe(true);
    expect(rightClick(document.getElementById("mute")!)).toBe(true);
  });

  it("入力欄では貼り付けのために既定のメニューを残す", () => {
    document.body.innerHTML = `<input id="invite" /><textarea id="note"></textarea><div id="edit" contenteditable="true"><span id="inner">x</span></div>`;
    release = suppressDefaultContextMenu(document);
    expect(rightClick(document.getElementById("invite")!)).toBe(false);
    expect(rightClick(document.getElementById("note")!)).toBe(false);
    expect(rightClick(document.getElementById("inner")!)).toBe(false);
  });

  it("外したあとは抑えない", () => {
    document.body.innerHTML = `<div id="strip"></div>`;
    suppressDefaultContextMenu(document)();
    expect(rightClick(document.getElementById("strip")!)).toBe(false);
  });
});
