// SPDX-License-Identifier: AGPL-3.0-only
// ルーティング画面の編集操作。画面に出している構成から、1 つの操作を加えた新しい構成を作る純粋関数。
// 作った構成はそのままエンジンへステージングし、検証と表示はエンジンから戻った状態で行う（エンジン主権）。
// 構成が正しいかはここでは判断しない。問題のある構成もステージングして、エンジンの検証の結果で示す。

import type {
  BusKind,
  RoutingBus,
  RoutingCheck,
  RoutingConfig,
  RoutingInfo,
  RoutingInsert,
  RoutingInstrument,
  RoutingMidiRoute,
  RoutingOutput,
  RoutingSend,
} from "../../ipc/messages";

/** 種類ごとの entity_id の接頭辞。エンジンの検証と同じ値（docs/adr/0026-routing-staging.md）。 */
export const kRoutingIdPrefix = {
  bus: "bus-",
  output: "out-",
  send: "send-",
  delay: "delay-",
  insert: "fx-",
  instrument: "inst-",
  midiRoute: "midi-",
} as const;

/** 新しい遅延ノードの遅延（ms）。フィードバックの戻りとして聞き分けやすい長さにする。 */
export const kDefaultDelayMs = 250;

/** 追加の出力の先頭チャンネルの上限。出力デバイスの 64 チャンネルのうち、ステレオの組の先頭は 62 まで。 */
export const kMaxOutputFirstChannel = 62;

/** メインの出力（チャンネル 0〜1）の次の、追加の出力が使える最初のチャンネル。 */
const kFirstExtraChannel = 2;

/**
 * 編集欄の行のクラス。問題のある項目とループに含まれる項目を強調する。
 * @param check ステージング中の構成の検証の結果。適用中の構成を出しているときは null
 */
export function rowClassOf(check: RoutingCheck | null, entityId: string): string {
  if (check?.issue_entity_id === entityId) return "routing-row routing-row--issue";
  if (check?.looped_entity_ids.includes(entityId) === true) return "routing-row routing-row--loop";
  return "routing-row";
}

/** 画面で編集する構成。ステージング中の構成があればそれを、なければ適用中の構成を出す。 */
export function editingConfig(routing: RoutingInfo): RoutingConfig {
  return routing.staged?.config ?? routing.applied;
}

/**
 * まだ使われていない entity_id を作る。
 * 適用中の構成とレベルにある ID も避ける。消したバスと同じ ID で新しいバスを作ると、エンジンが前のバスの
 * フェーダーとミュートを引き継いでしまい、新しいバスがミュートで始まらなくなるため。
 * @param prefix 種類の接頭辞
 * @param routing ルーティング全体の状態
 * @param config 編集中の構成
 */
export function nextRoutingId(prefix: string, routing: RoutingInfo, config: RoutingConfig): string {
  const used = new Set<string>([
    ...allIds(routing.applied),
    ...allIds(config),
    ...routing.levels.map((l) => l.entity_id),
  ]);
  for (let n = 1; ; n += 1) {
    const id = `${prefix}${n}`;
    if (!used.has(id)) return id;
  }
}

function allIds(config: RoutingConfig): string[] {
  return [
    ...config.buses.map((b) => b.entity_id),
    ...config.outputs.map((o) => o.entity_id),
    ...config.sends.map((s) => s.entity_id),
    ...config.delays.map((d) => d.entity_id),
    ...config.inserts.map((i) => i.entity_id),
    ...config.instruments.map((i) => i.entity_id),
    ...config.midi_routes.map((r) => r.entity_id),
  ];
}

/** バスを足す。 */
export function addBus(config: RoutingConfig, bus: RoutingBus): RoutingConfig {
  return { ...config, buses: [...config.buses, bus] };
}

/** 追加の出力を足す。チャンネルは、メインの出力とほかの出力に重ならない最初の組にする。 */
export function addOutput(
  config: RoutingConfig,
  output: Omit<RoutingOutput, "device_channel">,
): RoutingConfig {
  const used = new Set(config.outputs.flatMap((o) => [o.device_channel, o.device_channel + 1]));
  let channel = kFirstExtraChannel;
  while (channel < kMaxOutputFirstChannel && (used.has(channel) || used.has(channel + 1))) {
    channel += 2;
  }
  return { ...config, outputs: [...config.outputs, { ...output, device_channel: channel }] };
}

/** 遅延ノードを足す。 */
export function addDelay(config: RoutingConfig, entityId: string): RoutingConfig {
  return {
    ...config,
    delays: [...config.delays, { entity_id: entityId, delay_ms: kDefaultDelayMs }],
  };
}

/** センドを足す。 */
export function addSend(config: RoutingConfig, send: RoutingSend): RoutingConfig {
  return { ...config, sends: [...config.sends, send] };
}

/** 手動ディレイを足す。 */
export function addInputDelay(config: RoutingConfig, stripId: string): RoutingConfig {
  return { ...config, input_delays: [...config.input_delays, { strip_id: stripId, delay_ms: 0 }] };
}

/**
 * バス、出力、遅延ノードを取り除く。そのノードを端点とするセンドも一緒に取り除く。
 * 端点のないセンドを残しても適用できないので、操作 1 回で適用できる形に戻せるようにする。
 */
export function removeNode(config: RoutingConfig, entityId: string): RoutingConfig {
  return {
    ...config,
    buses: config.buses.filter((b) => b.entity_id !== entityId),
    outputs: config.outputs.filter((o) => o.entity_id !== entityId),
    delays: config.delays.filter((d) => d.entity_id !== entityId),
    sends: config.sends.filter((s) => s.from !== entityId && s.to !== entityId),
    // 挿す先がなくなった挿入は、エンジンの検証で UNKNOWN_NODE になるので一緒に取り除く。
    inserts: config.inserts.filter((i) => i.target !== entityId),
    // 流す先のバスがなくなった音源は、音源と MIDI の経路を残して Master へ流し直す。音源を消すと
    // 弾いている人の音が消えるうえ、VSTi の読み込みからやり直しになるため。音源の段は初期ミュートの
    // ままなので、流し直しても適用の前後で急に音が出ることはない。
    instruments: config.instruments.map((i) =>
      i.target === entityId ? { ...i, target: "master" } : i,
    ),
  };
}

/** 挿入を足す。挿す先の末尾（最後に処理する位置）に置く。 */
export function addInsert(config: RoutingConfig, insert: RoutingInsert): RoutingConfig {
  return { ...config, inserts: [...config.inserts, insert] };
}

/** 挿入を取り除く。 */
export function removeInsert(config: RoutingConfig, entityId: string): RoutingConfig {
  return { ...config, inserts: config.inserts.filter((i) => i.entity_id !== entityId) };
}

/**
 * 挿入のプラグインを読み込み直す。同じ位置のまま、entity_id だけを新しくする。
 * 失敗したプラグインの状態は分からないので、エンジンは同じ挿入を再開しない。新しい挿入として
 * 読み込み直させるのが、失敗を解く唯一の操作になる（docs/adr/0041-plugin-editor-and-failure-notice.md）。
 * @param newId 新しい entity_id
 */
export function reloadInsert(
  config: RoutingConfig,
  entityId: string,
  newId: string,
): RoutingConfig {
  return {
    ...config,
    inserts: config.inserts.map((i) => (i.entity_id === entityId ? { ...i, entity_id: newId } : i)),
  };
}

/** 挿入のプラグインを選び直す。選び直すと、エンジンは新しいプラグインを読み込む。 */
export function updateInsertPlugin(
  config: RoutingConfig,
  entityId: string,
  pluginId: string,
): RoutingConfig {
  return {
    ...config,
    inserts: config.inserts.map((i) =>
      i.entity_id === entityId ? { ...i, plugin_id: pluginId } : i,
    ),
  };
}

/** センドを取り除く。 */
export function removeSend(config: RoutingConfig, entityId: string): RoutingConfig {
  return { ...config, sends: config.sends.filter((s) => s.entity_id !== entityId) };
}

/** 手動ディレイを取り除く。 */
export function removeInputDelay(config: RoutingConfig, stripId: string): RoutingConfig {
  return { ...config, input_delays: config.input_delays.filter((d) => d.strip_id !== stripId) };
}

/** バスの名前か種類を変える。 */
export function updateBus(
  config: RoutingConfig,
  entityId: string,
  patch: Partial<{ name: string; kind: BusKind }>,
): RoutingConfig {
  return {
    ...config,
    buses: config.buses.map((b) => (b.entity_id === entityId ? { ...b, ...patch } : b)),
  };
}

/** 出力の名前かチャンネルを変える。 */
export function updateOutput(
  config: RoutingConfig,
  entityId: string,
  patch: Partial<Omit<RoutingOutput, "entity_id">>,
): RoutingConfig {
  return {
    ...config,
    outputs: config.outputs.map((o) => (o.entity_id === entityId ? { ...o, ...patch } : o)),
  };
}

/** センドの送り元、送り先、取り出す位置を変える。 */
export function updateSend(
  config: RoutingConfig,
  entityId: string,
  patch: Partial<Omit<RoutingSend, "entity_id">>,
): RoutingConfig {
  return {
    ...config,
    sends: config.sends.map((s) => (s.entity_id === entityId ? { ...s, ...patch } : s)),
  };
}

/** 遅延ノードの遅延を変える。 */
export function updateDelay(
  config: RoutingConfig,
  entityId: string,
  delayMs: number,
): RoutingConfig {
  return {
    ...config,
    delays: config.delays.map((d) => (d.entity_id === entityId ? { ...d, delay_ms: delayMs } : d)),
  };
}

/** 手動ディレイの遅延を変える。 */
export function updateInputDelay(
  config: RoutingConfig,
  stripId: string,
  delayMs: number,
): RoutingConfig {
  return {
    ...config,
    input_delays: config.input_delays.map((d) =>
      d.strip_id === stripId ? { ...d, delay_ms: delayMs } : d,
    ),
  };
}

/** 音源を足す。 */
export function addInstrument(config: RoutingConfig, instrument: RoutingInstrument): RoutingConfig {
  return { ...config, instruments: [...config.instruments, instrument] };
}

/**
 * 音源を取り除く。その音源へ送る MIDI の経路と、音源から出るセンドも一緒に取り除く。
 * 送り先のない経路やセンドを残しても適用できないので、操作 1 回で適用できる形に戻せるようにする。
 */
export function removeInstrument(config: RoutingConfig, entityId: string): RoutingConfig {
  return {
    ...config,
    instruments: config.instruments.filter((i) => i.entity_id !== entityId),
    midi_routes: config.midi_routes.filter((r) => r.instrument !== entityId),
    sends: config.sends.filter((s) => s.from !== entityId),
  };
}

/** 音源の名前、VSTi、流す先を変える。VSTi を選び直すと、エンジンは新しい VSTi を読み込む。 */
export function updateInstrument(
  config: RoutingConfig,
  entityId: string,
  patch: Partial<Omit<RoutingInstrument, "entity_id">>,
): RoutingConfig {
  return {
    ...config,
    instruments: config.instruments.map((i) => (i.entity_id === entityId ? { ...i, ...patch } : i)),
  };
}

/**
 * 音源の VSTi を読み込み直す。entity_id だけを新しくし、MIDI の経路とセンドも新しい entity_id へ
 * 付け替える。挿入と同じく、失敗した VSTi を新しい音源として読み込み直させるのが失敗を解く操作になる。
 * 新しい entity_id の音源の段はミュートで始まる。
 * @param newId 新しい entity_id
 */
export function reloadInstrument(
  config: RoutingConfig,
  entityId: string,
  newId: string,
): RoutingConfig {
  return {
    ...config,
    instruments: config.instruments.map((i) =>
      i.entity_id === entityId ? { ...i, entity_id: newId } : i,
    ),
    midi_routes: config.midi_routes.map((r) =>
      r.instrument === entityId ? { ...r, instrument: newId } : r,
    ),
    sends: config.sends.map((s) => (s.from === entityId ? { ...s, from: newId } : s)),
  };
}

/** MIDI の経路を足す。 */
export function addMidiRoute(config: RoutingConfig, route: RoutingMidiRoute): RoutingConfig {
  return { ...config, midi_routes: [...config.midi_routes, route] };
}

/** MIDI の経路の送り元か送り先を変える。 */
export function updateMidiRoute(
  config: RoutingConfig,
  entityId: string,
  patch: Partial<Omit<RoutingMidiRoute, "entity_id">>,
): RoutingConfig {
  return {
    ...config,
    midi_routes: config.midi_routes.map((r) => (r.entity_id === entityId ? { ...r, ...patch } : r)),
  };
}

/** MIDI の経路を取り除く。 */
export function removeMidiRoute(config: RoutingConfig, entityId: string): RoutingConfig {
  return { ...config, midi_routes: config.midi_routes.filter((r) => r.entity_id !== entityId) };
}
