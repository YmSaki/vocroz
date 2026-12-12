// SPDX-License-Identifier: AGPL-3.0-only
import { describe, expect, it } from "vitest";
import type { RoutingConfig, RoutingInfo } from "../../ipc/messages";
import {
  addOutput,
  nextRoutingId,
  reloadInsert,
  reloadInstrument,
  removeInstrument,
  removeNode,
} from "./routing-edit";

function empty(): RoutingConfig {
  return {
    buses: [],
    outputs: [],
    sends: [],
    delays: [],
    input_delays: [],
    inserts: [],
    instruments: [],
    midi_routes: [],
  };
}

function info(applied: RoutingConfig): RoutingInfo {
  return {
    entity_id: "routing",
    revision: 1,
    applied,
    feedback_approved: false,
    staged: null,
    levels: applied.buses.map((b) => ({
      entity_id: b.entity_id,
      revision: 1,
      gain_db: 0,
      muted: false,
    })),
  };
}

describe("nextRoutingId", () => {
  it("適用中の構成で使っている ID を、編集中に消しても使い直さない", () => {
    const applied = {
      ...empty(),
      buses: [{ entity_id: "bus-1", name: "A", kind: "USER" as const }],
    };
    const editing = removeNode(applied, "bus-1");
    // bus-1 を使い直すと、エンジンが前のバスのミュートの解除を引き継いでしまう。
    expect(nextRoutingId("bus-", info(applied), editing)).toBe("bus-2");
  });
});

describe("addOutput", () => {
  it("メインの出力とほかの出力に重ならない最初のチャンネルの組を選ぶ", () => {
    const config = {
      ...empty(),
      outputs: [{ entity_id: "out-1", name: "A", device_channel: 2 }],
    };
    expect(addOutput(config, { entity_id: "out-2", name: "B" }).outputs[1]?.device_channel).toBe(4);
  });
});

describe("removeNode", () => {
  it("ノードを端点とするセンドも取り除く", () => {
    const config: RoutingConfig = {
      ...empty(),
      buses: [{ entity_id: "bus-1", name: "A", kind: "USER" }],
      outputs: [{ entity_id: "out-1", name: "B", device_channel: 2 }],
      sends: [
        { entity_id: "send-1", from: "ch1", to: "bus-1", tap: "PRE_FADER" },
        { entity_id: "send-2", from: "master", to: "out-1", tap: "POST_FADER" },
      ],
    };
    expect(removeNode(config, "bus-1").sends.map((s) => s.entity_id)).toEqual(["send-2"]);
  });
});

describe("挿入の ID", () => {
  it("読み込み直した挿入は、適用中の挿入と同じ ID を使わず、位置はそのまま残す", () => {
    const applied: RoutingConfig = {
      ...empty(),
      inserts: [
        { entity_id: "fx-1", target: "master", plugin_id: "A" },
        { entity_id: "fx-2", target: "master", plugin_id: "B" },
      ],
    };
    const id = nextRoutingId("fx-", info(applied), applied);
    expect(id).toBe("fx-3");
    // 同じ ID のままでは、エンジンは失敗した挿入を読み込み直さない。
    expect(reloadInsert(applied, "fx-1", id).inserts.map((i) => i.entity_id)).toEqual([
      "fx-3",
      "fx-2",
    ]);
  });
});

/** ピアノの音源を Bus 1 へ流し、キーボードとストリップ ch1 の MIDI を送る構成。 */
function withPiano(): RoutingConfig {
  return {
    ...empty(),
    buses: [{ entity_id: "bus-1", name: "A", kind: "USER" }],
    instruments: [{ entity_id: "inst-1", name: "Piano", plugin_id: "synth", target: "bus-1" }],
    midi_routes: [
      { entity_id: "midi-1", source_kind: "DEVICE", source_id: "kb", instrument: "inst-1" },
      { entity_id: "midi-2", source_kind: "STRIP", source_id: "ch1", instrument: "inst-1" },
    ],
    sends: [{ entity_id: "send-1", from: "inst-1", to: "bus-1", tap: "PRE_FADER" }],
  };
}

describe("音源", () => {
  it("取り除くと、音源へ送る MIDI の経路と音源から出るセンドも取り除く", () => {
    const config = removeInstrument(withPiano(), "inst-1");
    expect(config.instruments).toEqual([]);
    expect(config.midi_routes).toEqual([]);
    expect(config.sends).toEqual([]);
  });

  it("読み込み直すと、経路とセンドを新しい ID へ付け替える", () => {
    const config = reloadInstrument(withPiano(), "inst-1", "inst-2");
    expect(config.instruments.map((i) => i.entity_id)).toEqual(["inst-2"]);
    expect(config.midi_routes.map((r) => r.instrument)).toEqual(["inst-2", "inst-2"]);
    expect(config.sends[0]?.from).toBe("inst-2");
  });

  it("流す先のバスを消すと、音源は Master へ流し直す", () => {
    const config = removeNode(withPiano(), "bus-1");
    expect(config.instruments[0]?.target).toBe("master");
    expect(config.midi_routes).toHaveLength(2);
  });

  it("新しい ID は音源と MIDI の経路の ID も避ける", () => {
    const applied = withPiano();
    expect(nextRoutingId("inst-", info(applied), applied)).toBe("inst-2");
    expect(nextRoutingId("midi-", info(applied), applied)).toBe("midi-3");
  });
});
