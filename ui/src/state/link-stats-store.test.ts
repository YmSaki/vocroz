// SPDX-License-Identifier: AGPL-3.0-only
// 受信の統計値のストアのテスト。

import { describe, expect, it } from "vitest";
import { LinkStatsStore } from "./link-stats-store";

describe("LinkStatsStore", () => {
  it("届いた一覧で置き換え、一覧にないチャンネルの値を残さない", () => {
    const store = new LinkStatsStore();
    const empty = { jitter_ms: null, buffer_ms: null, late_ratio: null, loss_ratio: null };
    store.apply({
      type: "link_stats",
      stats: { ch1: { jitter_ms: 2, buffer_ms: 12, late_ratio: 0.02, loss_ratio: 0 } },
    });
    store.apply({ type: "link_stats", stats: { ch2: empty } });
    expect(store.get()).toEqual({ ch2: empty });
  });
});
