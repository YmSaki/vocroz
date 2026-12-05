// SPDX-License-Identifier: AGPL-3.0-only
// 渡された招待のストアのテスト。

import { describe, expect, it } from "vitest";
import { InviteStore } from "./invite-store";

describe("InviteStore", () => {
  it("invite_received だけを取り込み、受け取るたびに番号を進める", () => {
    const store = new InviteStore();
    store.apply({ type: "notice", severity: "info", code: "x", params: {} });
    expect(store.get()).toBeNull();
    store.apply({ type: "invite_received", invite: "7KQ2-M9XD" });
    expect(store.get()).toEqual({ invite: "7KQ2-M9XD", serial: 1 });
    // 同じ招待でも、入力欄に入れ直せるよう別の値にする。
    store.apply({ type: "invite_received", invite: "7KQ2-M9XD" });
    expect(store.get()).toEqual({ invite: "7KQ2-M9XD", serial: 2 });
  });
});
