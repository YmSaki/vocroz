// SPDX-License-Identifier: AGPL-3.0-only
// エンジンとの経路の状態のストアのテスト。

import { describe, expect, it } from "vitest";
import { FakeMixerEngine } from "../ipc/fake-engine/fake-mixer-engine";
import { EngineLinkStore } from "./engine-link-store";

describe("EngineLinkStore", () => {
  it("engine_lost で lost になり、次のスナップショットで attached に戻る", () => {
    const store = new EngineLinkStore();
    expect(store.get()).toBe("connecting");
    const snapshot = new FakeMixerEngine({ meterIntervalMs: 0 }).snapshot();
    store.apply({ type: "mixer_snapshot", snapshot });
    expect(store.get()).toBe("attached");
    store.apply({ type: "engine_lost" });
    expect(store.get()).toBe("lost");
    // 経路を失っている間に届いたほかのメッセージでは戻らない。
    store.apply({ type: "meters", levels: {} });
    expect(store.get()).toBe("lost");
    store.apply({ type: "mixer_snapshot", snapshot });
    expect(store.get()).toBe("attached");
  });
});
