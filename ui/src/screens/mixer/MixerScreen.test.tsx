// SPDX-License-Identifier: AGPL-3.0-only
// ミキサー画面の受け入れ。
// AT-A04 の UI 部分: 子機側と親機側のミュートの理由を区別して表示し、-∞ dB とミュートを区別する。
//   ミュートの表示は ACK のあとに変わり、ミュートを繰り返しても NO SIGNAL と誤表示しない。
// AT-A09 の UI 部分: 開発中のボタンはトーストを出すだけで、ウィンドウも状態も変えない。
// 更新: セッション中は適用せずに理由を知らせ、セッションがなければ ACK のあとに表示を変える。
import { act, fireEvent, render, screen, within } from "@testing-library/preact";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { EngineClient } from "../../ipc/engine-client";
import { FakeMixerEngine } from "../../ipc/fake-engine/fake-mixer-engine";
import { LinkStatsStore } from "../../state/link-stats-store";
import { MeterStore } from "../../state/meter-store";
import { EngineLinkStore } from "../../state/engine-link-store";
import { MixerStore } from "../../state/mixer-store";
import { OptimisticStore } from "../../state/optimistic-store";
import { PluginStore } from "../../state/plugin-store";
import { ToastStore } from "../../state/toast-store";
import { DiagnosticsStore } from "../../state/diagnostics-store";
import { UpdateStore } from "../../state/update-store";
import { FakeTimers } from "../../utils/fake-timers";
import { connectContinuousFeedback, connectNotices } from "../shared/feedback";
import { kFakeDiagnosticsMs } from "../../ipc/fake-engine/fake-diagnostics";
import { MixerScreen } from "./MixerScreen";

let timers: FakeTimers;
let engine: FakeMixerEngine;
let toasts: ToastStore;
let updates: UpdateStore;
let diagnostics: DiagnosticsStore;
let openedRouting: number;
let openedProduction: number;

/** 時刻を進め、ACK を待つ Promise の解決と再描画まで済ませる。 */
async function advance(ms: number) {
  await act(async () => timers.advance(ms));
}

function strip(name: string): HTMLElement {
  return screen.getByRole("region", { name: `${name} のチャンネル` });
}

beforeEach(async () => {
  timers = new FakeTimers();
  engine = new FakeMixerEngine({ timers, meterIntervalMs: 0, latencyMs: 10 });
  const client = new EngineClient(engine, timers);
  const store = new MixerStore();
  const engineLink = new EngineLinkStore();
  const optimistic = new OptimisticStore();
  toasts = new ToastStore(timers, () => 0);
  const linkStats = new LinkStatsStore();
  updates = new UpdateStore();
  diagnostics = new DiagnosticsStore();
  const plugins = new PluginStore();
  openedRouting = 0;
  openedProduction = 0;
  client.subscribe((m) => {
    store.apply(m);
    plugins.apply(m);
    engineLink.apply(m);
    updates.apply(m);
    diagnostics.apply(m);
    if (m.type === "link_stats") linkStats.apply(m);
  });
  connectContinuousFeedback(client, optimistic, toasts);
  connectNotices(client, toasts);
  render(
    <MixerScreen
      client={client}
      store={store}
      engineLink={engineLink}
      optimistic={optimistic}
      meters={new MeterStore(timers)}
      linkStats={linkStats}
      toasts={toasts}
      updates={updates}
      diagnostics={diagnostics}
      plugins={plugins}
      onOpenRouting={() => {
        openedRouting += 1;
      }}
      onOpenMedia={() => {}}
      onOpenProduction={() => {
        openedProduction += 1;
      }}
      writeClipboard={() => Promise.resolve()}
      build={{
        version: "0.1.0",
        sourceUrl: "https://example.invalid/vocroz",
        sourceRevision: undefined,
      }}
      loadNotices={() => Promise.resolve("Preact 10.29.8\nMIT License")}
    />,
  );
  client.hello();
  await advance(20);
});

afterEach(() => vi.restoreAllMocks());

describe("ミュートの表示（AT-A04）", () => {
  it("子機側の送信ミュートと親機側のチャンネルミュートを、ラベルで区別して表示する", async () => {
    // Gt 佐藤: 子機も親機もミュート。Vo 山田: 親機だけミュート。
    const gt = strip("Gt 佐藤");
    expect(within(gt).getByText("子機MUTE").closest(".mute-badge")?.classList).toContain(
      "mute-badge--on",
    );
    expect(
      within(gt).getByRole("button", { name: "Gt 佐藤 のミュート" }).getAttribute("aria-pressed"),
    ).toBe("true");

    const vo = strip("Vo 山田");
    expect(within(vo).getByText("子機MUTE").closest(".mute-badge")?.classList).not.toContain(
      "mute-badge--on",
    );
    expect(
      within(vo).getByRole("button", { name: "Vo 山田 のミュート" }).getAttribute("aria-pressed"),
    ).toBe("true");
  });

  it("子機側の送信ミュートは親機から操作できない（ボタンにしない）", async () => {
    const gt = strip("Gt 佐藤");
    expect(within(gt).queryByRole("button", { name: /子機MUTE/ })).toBeNull();
  });

  it("-∞ dB とミュートを区別して表示する", async () => {
    // Cho 伊藤は -∞ dB。チャンネルミュートを解除しても -∞ dB の表示のままで、MUTE は消える。
    const cho = strip("Cho 伊藤");
    const mute = within(cho).getByRole("button", { name: "Cho 伊藤 のミュート" });
    fireEvent.click(mute);
    await advance(20);
    expect(mute.getAttribute("aria-pressed")).toBe("false");
    expect(within(cho).getByText("-∞")).toBeTruthy();
  });

  it("ミュートの表示は ACK のあとに変わる", async () => {
    const vo = strip("Vo 山田");
    const mute = within(vo).getByRole("button", { name: "Vo 山田 のミュート" });
    fireEvent.click(mute);
    expect(mute.getAttribute("aria-pressed")).toBe("true");
    expect(mute.getAttribute("aria-busy")).toBe("true");
    await advance(20);
    expect(mute.getAttribute("aria-pressed")).toBe("false");
    expect(mute.getAttribute("aria-busy")).toBe("false");
  });

  it("ミュートと解除を繰り返しても NO SIGNAL と表示しない", async () => {
    const vo = strip("Vo 山田");
    const mute = within(vo).getByRole("button", { name: "Vo 山田 のミュート" });
    for (let i = 0; i < 6; i++) {
      fireEvent.click(mute);
      await advance(20);
    }
    expect(within(vo).queryByText("NO SIGNAL")).toBeNull();
  });

  it("エンジンの安全ミュートを SAFETY MUTE として区別し、出力デバイスの消失をステータス帯に残す", async () => {
    act(() => engine.simulateOutputLost());
    const master = screen.getByRole("region", { name: "Master" });
    expect(within(master).getByRole("button", { name: "Master のミュート" }).textContent).toBe(
      "SAFETY MUTE",
    );
    expect(screen.getByText("出力デバイス消失")).toBeTruthy();
    await advance(10_000);
    expect(screen.getByText("出力デバイス消失")).toBeTruthy();
  });
});

describe("出力デバイスの選択", () => {
  function outputSelect(): HTMLSelectElement {
    return screen.getByRole("combobox", { name: "出力デバイスを選ぶ" });
  }

  it("選んだデバイスは ACK のあとに表示し、Master のミュートは変えない", async () => {
    expect(outputSelect().value).toBe("usb");
    fireEvent.change(outputSelect(), { target: { value: "onboard" } });
    await advance(20);
    expect(engine.snapshot().session.output_device_id).toBe("onboard");
    expect(outputSelect().value).toBe("onboard");
    expect(engine.snapshot().master.master_muted).toBe(true);
  });

  it("開けないデバイスはトーストで知らせ、出力なしと表示する", async () => {
    fireEvent.change(outputSelect(), { target: { value: "broken" } });
    await advance(20);
    expect(screen.getByText(/出力デバイスを開けません/)).toBeTruthy();
    expect(outputSelect().value).toBe("");
  });

  it("消失したあとは、見つからないデバイスを選択中として示し、選び直せる", async () => {
    act(() => engine.simulateOutputLost());
    expect(outputSelect().selectedOptions[0]?.textContent).toBe("（見つからないデバイス）");
    fireEvent.change(outputSelect(), { target: { value: "usb" } });
    await advance(20);
    expect(engine.snapshot().session.output_device_state).toBe("OPEN");
    expect(screen.queryByText("出力デバイス消失")).toBeNull();
  });
});

describe("フェーダーの楽観的更新", () => {
  it("ドラッグ中は手元の値を表示し、ACK が 500 ms 来なければ戻して警告する", async () => {
    // エンジンに届かない状況を再現するため、連続値のコマンドだけを捨てる。
    const deliver = engine.send.bind(engine);
    vi.spyOn(engine, "send").mockImplementation((m) => {
      if (m.type !== "set_gain") deliver(m);
    });
    const vo = strip("Vo 山田");
    const slider = within(vo).getByRole("slider");
    fireEvent.pointerDown(slider, { pointerId: 1, button: 0, clientY: 100 });
    fireEvent.pointerMove(slider, { pointerId: 1, clientY: 80 });
    expect(within(vo).getByText("+4.0")).toBeTruthy();
    await advance(500);
    expect(within(vo).getByText("0.0")).toBeTruthy();
    expect(toasts.get().visible.some((t) => t.severity === "warning")).toBe(true);
  });

  it("ACK が届いたら操作の終了後にエンジンの値の表示に戻す", async () => {
    const vo = strip("Vo 山田");
    const slider = within(vo).getByRole("slider");
    fireEvent.pointerDown(slider, { pointerId: 1, button: 0, clientY: 100 });
    fireEvent.pointerMove(slider, { pointerId: 1, clientY: 80 });
    fireEvent.pointerUp(slider, { pointerId: 1, clientY: 80 });
    await advance(50);
    expect(within(vo).getByText("+4.0")).toBeTruthy();
    expect(engine.snapshot().channels[0]?.gain_db).toBe(4);
    expect(toasts.get().history).toHaveLength(0);
  });
});

describe("開発中のボタン（AT-A09）", () => {
  it("押してもトーストを出すだけで、ウィンドウを開かず、エンジンにコマンドを送らない", async () => {
    const open = vi.spyOn(window, "open").mockImplementation(() => null);
    const send = vi.spyOn(engine, "send");
    const before = JSON.stringify(engine.snapshot());
    const buttons = Array.from(document.querySelectorAll<HTMLButtonElement>("[data-planned]"));
    // ツールバーの 2 機能。各ストリップの FX と「MIDI・VST 音源」はルーティング画面を、「映像」は
    // 映像の画面を開くので、開発中ではない。
    expect(buttons.length).toBe(2);
    for (const button of buttons) fireEvent.click(button);
    await advance(20);
    expect(open).not.toHaveBeenCalled();
    expect(send).not.toHaveBeenCalled();
    expect(JSON.stringify(engine.snapshot())).toBe(before);
    expect(screen.queryByRole("dialog")).toBeNull();
    expect(screen.queryByRole("alertdialog")).toBeNull();
    const history = toasts.get().history;
    expect(history).toHaveLength(buttons.length);
    expect(history.every((t) => t.severity === "info" && t.text.includes("開発中"))).toBe(true);
    expect(toasts.get().visible.length).toBeLessThanOrEqual(3);
  });
});

describe("映像の画面", () => {
  it("ツールバーの「映像」で映像の画面を開く（開発中のトーストは出さない）", async () => {
    fireEvent.click(screen.getByRole("button", { name: "映像" }));
    await advance(20);
    expect(openedProduction).toBe(1);
    expect(toasts.get().history).toHaveLength(0);
  });
});

describe("セッションの終了", () => {
  it("取り消せない操作なので確認ダイアログを出し、既定のフォーカスをキャンセルに置く", async () => {
    fireEvent.click(screen.getByRole("button", { name: "セッションを終了" }));
    const dialog = screen.getByRole("alertdialog");
    expect(document.activeElement?.textContent).toBe("キャンセル");
    fireEvent.click(within(dialog).getByRole("button", { name: "キャンセル" }));
    await advance(20);
    expect(engine.snapshot().session.state).toBe("ACTIVE");
  });
});

describe("招待の作り直し", () => {
  it("確認ダイアログを出さずに送り、ACK のあとに古い招待を消して新しい招待を表示する", async () => {
    const before = engine.snapshot().session.invite_url;
    expect(before).not.toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "招待を作り直す" }));
    expect(screen.queryByRole("alertdialog")).toBeNull();
    // ACK までは表示を変えない。
    expect(screen.getByRole("button", { name: "招待をコピー" })).toBeTruthy();
    await advance(20);
    expect(screen.queryByRole("button", { name: "招待をコピー" })).toBeNull();
    expect(screen.getByText("招待を発行中…")).toBeTruthy();
    await advance(500);
    const after = engine.snapshot().session.invite_url;
    expect(after).not.toBeNull();
    expect(after).not.toBe(before);
    expect(screen.getByRole("button", { name: "招待をコピー" })).toBeTruthy();
    expect(screen.queryByText("招待を発行中…")).toBeNull();
  });
});

describe("更新", () => {
  it("更新があれば「更新して再起動」を出し、セッション中は適用せずに理由を知らせる", async () => {
    const button = screen.getByRole("button", { name: "更新して再起動" });
    expect(button.getAttribute("title")).toBe("更新版 1.0.1 が利用可能です");
    fireEvent.click(button);
    await advance(20);
    expect(engine.updates.info().state).toBe("IDLE");
    expect(toasts.get().history.map((t) => t.text)).toContain(
      "更新版 1.0.1 はセッションの終了後に適用できます。",
    );
    expect(screen.getByRole("button", { name: "更新して再起動" })).toBeTruthy();
  });

  it("セッションがなければ、ACK のあとに「更新しています」に変わる", async () => {
    fireEvent.click(screen.getByRole("button", { name: "セッションを終了" }));
    fireEvent.click(
      within(screen.getByRole("alertdialog")).getByRole("button", { name: "終了する" }),
    );
    await advance(2000);
    expect(engine.snapshot().session.state).toBe("IDLE");
    fireEvent.click(screen.getByRole("button", { name: "更新して再起動" }));
    // ACK までは表示を変えない。
    expect(screen.queryByText("更新しています…")).toBeNull();
    await advance(20);
    expect(screen.getByText("更新しています…")).toBeTruthy();
    expect(engine.updates.info().state).toBe("APPLYING");
  });
});

describe("診断レポート", () => {
  it("ツールバーから作り、作成中は押せず、作り終えたら通知を出す", async () => {
    fireEvent.click(screen.getByRole("button", { name: "診断レポートを作る" }));
    await advance(20);
    expect(
      screen.getByRole("button", { name: "診断レポートを作成中…" }).hasAttribute("disabled"),
    ).toBe(true);
    await advance(kFakeDiagnosticsMs);
    expect(screen.getByRole("button", { name: "診断レポートを作る" })).toBeTruthy();
    expect(toasts.get().history).toContainEqual(
      expect.objectContaining({
        text: "診断レポートを作りました。",
        hint: "開いたフォルダのファイルをサポートに送ってください。",
      }),
    );
  });
});

describe("参加の承認", () => {
  it("非モーダルのパネルで承認でき、承認した参加者のストリップはミュートで始まる", async () => {
    fireEvent.click(screen.getByRole("button", { name: /参加申請/ }));
    const panel = screen.getByRole("complementary", { name: "参加申請" });
    fireEvent.click(within(panel).getByRole("button", { name: "承認" }));
    await advance(20);
    const tp = strip("Tp 渡辺");
    expect(
      within(tp).getByRole("button", { name: "Tp 渡辺 のミュート" }).getAttribute("aria-pressed"),
    ).toBe("true");
    expect(within(tp).getByText("子機MUTE").closest(".mute-badge")?.classList).toContain(
      "mute-badge--on",
    );
  });
});

describe("返送モニター", () => {
  it("返送は OFF から始まり、押すと ACK のあとに ON になる", async () => {
    const vo = strip("Vo 山田");
    const toggle = within(vo).getByRole("button", { name: "Vo 山田 への返送" });
    expect(toggle.getAttribute("aria-pressed")).toBe("false");
    fireEvent.click(toggle);
    expect(toggle.getAttribute("aria-pressed")).toBe("false");
    await advance(20);
    expect(toggle.getAttribute("aria-pressed")).toBe("true");
    expect(engine.snapshot().channels.find((c) => c.name === "Vo 山田")?.return_muted).toBe(false);
  });
});

describe("目標遅延と受信の実測値", () => {
  it("目標遅延の選択はエンジンに送り、ACK のあとの状態で表示する", async () => {
    const select = screen.getByRole("combobox", { name: "全チャンネルの目標遅延" });
    expect((select as HTMLSelectElement).value).toBe("20");
    fireEvent.change(select, { target: { value: "40" } });
    await advance(20);
    expect(engine.snapshot().session.latency_target_ms).toBe(40);
    expect((select as HTMLSelectElement).value).toBe("40");
  });

  it("受信しているチャンネルに揺らぎとバッファの長さを示し、値のないチャンネルは記号で示す", async () => {
    await act(async () => engine.sendLinkStats());
    const vo = strip("Vo 山田");
    expect(within(vo).getByText("揺らぎ").nextElementSibling?.textContent).toMatch(
      /^\d+(\.\d)? ms$/,
    );
    const gt = strip("Gt 佐藤");
    expect(within(gt).getByText("揺らぎ").nextElementSibling?.textContent).toBe("—");
  });

  it("遅着と欠損の割合を百分率で示し、値のないチャンネルは記号で示す", async () => {
    await act(async () => engine.sendLinkStats());
    const vo = strip("Vo 山田");
    expect(within(vo).getByText("遅着").nextElementSibling?.textContent).toMatch(/^\d+(\.\d)? %$/);
    expect(within(vo).getByText("欠損").nextElementSibling?.textContent).toMatch(/^\d+(\.\d)? %$/);
    const gt = strip("Gt 佐藤");
    expect(within(gt).getByText("遅着").nextElementSibling?.textContent).toBe("—");
    expect(within(gt).getByText("欠損").nextElementSibling?.textContent).toBe("—");
  });
});

describe("エンジンの停止と再接続", () => {
  it("エンジンとの経路が閉じたら古い値を消して停止を表示し、コマンドを送らない", async () => {
    const send = vi.spyOn(engine, "send");
    await act(async () => engine.simulateEngineCrash());
    expect(screen.getByRole("alert").textContent).toContain("エンジンが停止しました");
    // 古いミキサーの値（チャンネル、Master、操作のボタン）は残さない。
    expect(screen.queryByRole("region", { name: "Vo 山田 のチャンネル" })).toBeNull();
    expect(screen.queryAllByRole("button")).toHaveLength(0);
    await advance(1000);
    expect(send).not.toHaveBeenCalled();
  });

  it("再接続してスナップショットが届いたら、全ミュートの初期状態で通常の表示に戻る", async () => {
    await act(async () => engine.simulateEngineCrash());
    await act(async () => engine.simulateEngineRestart());
    expect(screen.queryByRole("alert")).toBeNull();
    expect(screen.queryByRole("region", { name: "Vo 山田 のチャンネル" })).toBeNull();
    expect(engine.snapshot().master.master_muted).toBe(true);
    expect(
      screen.getByRole("button", { name: "Master のミュート" }).getAttribute("aria-pressed"),
    ).toBe("true");
  });
});

describe("MIDI と音源", () => {
  it("「MIDI・VST 音源」はルーティング画面を開く", () => {
    fireEvent.click(screen.getByRole("button", { name: "MIDI・VST 音源" }));
    expect(openedRouting).toBe(1);
  });

  it("MIDI Panic は確認なしで midi_panic を plugins へ送る", async () => {
    const send = vi.spyOn(engine, "send");
    fireEvent.click(screen.getByRole("button", { name: "MIDI Panic" }));
    await advance(20);
    expect(send).toHaveBeenCalledWith(
      expect.objectContaining({ type: "midi_panic", entity_id: "plugins" }),
    );
    expect(screen.queryByRole("alertdialog")).toBeNull();
    // 失敗の通知は出さない。
    expect(toasts.get().history.filter((t) => t.severity !== "info")).toHaveLength(0);
  });
});

describe("このアプリについて", () => {
  it("ボタンでバージョンとソースの入手先と第三者のライセンス文を非モーダルのパネルに出し、閉じられる", async () => {
    fireEvent.click(screen.getByRole("button", { name: "このアプリについて" }));
    await act(async () => {});
    const panel = screen.getByRole("complementary", { name: "このアプリについて" });
    expect(panel.textContent).toContain("0.1.0");
    expect(within(panel).getByRole("textbox", { name: "ソースコード" })).toHaveProperty(
      "value",
      "https://example.invalid/vocroz",
    );
    expect(panel.textContent).toContain("MIT License");
    // 非モーダル: ダイアログを出さず、ほかの操作を塞がない。
    expect(screen.queryByRole("dialog")).toBeNull();
    fireEvent.click(within(panel).getByRole("button", { name: "閉じる" }));
    expect(screen.queryByRole("complementary", { name: "このアプリについて" })).toBeNull();
  });
});
