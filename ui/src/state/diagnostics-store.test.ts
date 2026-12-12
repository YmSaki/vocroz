// SPDX-License-Identifier: AGPL-3.0-only
// 診断レポートの状態のストアのテスト。

import { describe, expect, it } from "vitest";
import type { DiagnosticsInfo } from "../ipc/messages";
import { DiagnosticsStore } from "./diagnostics-store";

describe("DiagnosticsStore", () => {
  it("diagnostics_updated だけを取り込む", () => {
    const store = new DiagnosticsStore();
    store.apply({ type: "notice", severity: "info", code: "x", params: {} });
    expect(store.get()).toBeNull();
    const diagnostics: DiagnosticsInfo = {
      entity_id: "diagnostics",
      revision: 1,
      state: "CREATING",
    };
    store.apply({ type: "diagnostics_updated", diagnostics });
    expect(store.get()).toEqual(diagnostics);
  });
});
