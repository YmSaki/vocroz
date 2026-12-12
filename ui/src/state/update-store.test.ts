// SPDX-License-Identifier: AGPL-3.0-only
// 更新の状態のストアのテスト。

import { describe, expect, it } from "vitest";
import type { UpdateInfo } from "../ipc/messages";
import { UpdateStore } from "./update-store";

describe("UpdateStore", () => {
  it("update_updated だけを取り込む", () => {
    const store = new UpdateStore();
    store.apply({ type: "notice", severity: "info", code: "x", params: {} });
    expect(store.get()).toBeNull();
    const update: UpdateInfo = {
      entity_id: "update",
      revision: 2,
      state: "IDLE",
      available_version: "1.0.1",
      last_check: "AVAILABLE",
    };
    store.apply({ type: "update_updated", update });
    expect(store.get()).toEqual(update);
  });
});
