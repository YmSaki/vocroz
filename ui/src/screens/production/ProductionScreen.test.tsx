// SPDX-License-Identifier: AGPL-3.0-only
// 映像の画面。離散の操作は ACK を待って表示を変え、レイヤーのドラッグだけは操作中に手元の値を出す
// （エンジン主権と楽観的更新）。プレビューは画面が出ている間だけ購読する。削除は確認してから送り、
// 開発中の機能は「開発中」と知らせるだけで状態を変えない。
import { act, fireEvent, render, screen, within } from "@testing-library/preact";
import { beforeEach, describe, expect, it } from "vitest";
import { EngineClient } from "../../ipc/engine-client";
import { FakeMixerEngine } from "../../ipc/fake-engine/fake-mixer-engine";
import type { UiToEngineMessage, VideoLayerGeometry } from "../../ipc/messages";
import { EngineLinkStore } from "../../state/engine-link-store";
import { OptimisticStore } from "../../state/optimistic-store";
import { ToastStore } from "../../state/toast-store";
import { VideoStore } from "../../state/video-store";
import { FakeTimers } from "../../utils/fake-timers";
import { connectNotices } from "../shared/feedback";
import { connectLayerGeometryFeedback } from "./layer-feedback";
import { ProductionScreen } from "./ProductionScreen";

let timers: FakeTimers;
let engine: FakeMixerEngine;
let client: EngineClient;
let toasts: ToastStore;
let sent: UiToEngineMessage[];
let closed: number;
let unmount: () => void;
let reopen: () => void;
let recordingAckDelay: number;

async function advance(ms: number) {
  await act(async () => timers.advance(ms));
}

const button = (name: string) => screen.getByRole<HTMLButtonElement>("button", { name });
const sentOf = (type: UiToEngineMessage["type"]) => sent.filter((m) => m.type === type);

beforeEach(async () => {
  timers = new FakeTimers();
  engine = new FakeMixerEngine({ timers, meterIntervalMs: 50, latencyMs: 10, random: () => 0 });
  // 画面が送ったメッセージを記録する。
  sent = [];
  const send = engine.send.bind(engine);
  engine.send = (message: UiToEngineMessage) => {
    sent.push(message);
    send(message);
  };
  recordingAckDelay = 0;
  const subscribe = engine.subscribe.bind(engine);
  engine.subscribe = (listener) =>
    subscribe((message) => {
      if (
        recordingAckDelay > 0 &&
        message.type === "ack" &&
        sent.some(
          (command) =>
            command.type === "set_video_recording" && command.request_id === message.request_id,
        )
      ) {
        timers.setTimeout(() => listener(message), recordingAckDelay);
      } else {
        listener(message);
      }
    });
  client = new EngineClient(engine, timers, "pv");
  const video = new VideoStore();
  const layerDrags = new OptimisticStore<VideoLayerGeometry>();
  const engineLink = new EngineLinkStore();
  toasts = new ToastStore(timers, () => 0);
  client.subscribe((m) => {
    engineLink.apply(m);
    video.apply(m);
  });
  connectNotices(client, toasts);
  connectLayerGeometryFeedback(client, layerDrags, toasts);
  closed = 0;
  reopen = () => {
    ({ unmount } = render(
      <ProductionScreen
        client={client}
        video={video}
        engineLink={engineLink}
        layerDrags={layerDrags}
        toasts={toasts}
        onClose={() => (closed += 1)}
        inOwnWindow
      />,
    ));
  };
  reopen();
  client.hello();
  await advance(20);
});

describe("映像の画面", () => {
  it("シーン、ソース、編集中のシーンのレイヤーを出し、閉じるボタンで窓を閉じる", () => {
    expect(screen.getByRole("listitem", { name: "メイン" })).toBeTruthy();
    expect(screen.getByRole("listitem", { name: "資料" })).toBeTruthy();
    expect(screen.getByRole("listitem", { name: "ロゴ" })).toBeTruthy();
    // 番組のシーン（メイン）を編集している。
    expect(screen.getByRole("button", { name: "ロゴ のレイヤー" })).toBeTruthy();
    fireEvent.click(button("閉じる"));
    expect(closed).toBe(1);
  });

  it("開いたらプレビューを購読し、閉じたら購読をやめる", async () => {
    await advance(400);
    expect(engine.video.previewEnabled()).toBe(true);
    await advance(200);
    expect(engine.video.processState()).toBe("RUNNING");
    unmount();
    await advance(20);
    expect(engine.video.previewEnabled()).toBe(false);
    const previews = sentOf("set_video_preview");
    expect(previews.map((m) => ("enabled" in m ? m.enabled : undefined))).toEqual([true, false]);
  });

  it("ソースの追加は ACK が来てから一覧に出る", async () => {
    fireEvent.click(button("ソースを追加"));
    const form = screen.getByRole("form", { name: "ソースを追加" });
    fireEvent.change(within(form).getByRole("combobox", { name: "種類" }), {
      target: { value: "STILL_IMAGE" },
    });
    fireEvent.input(within(form).getByRole("textbox", { name: "名前" }), {
      target: { value: "背景" },
    });
    fireEvent.input(
      within(form).getByRole("textbox", { name: "画像のファイル（メディアフォルダからのパス）" }),
      { target: { value: "images/bg.png" } },
    );
    fireEvent.click(within(form).getByRole("button", { name: "追加" }));
    expect(screen.queryByRole("listitem", { name: "背景" })).toBeNull();
    await advance(20);
    expect(screen.getByRole("listitem", { name: "背景" })).toBeTruthy();
    const added = sentOf("add_video_source")[0];
    expect(added).toMatchObject({ entity_id: "video", config: { kind: "STILL_IMAGE" } });
    if (added === undefined || !("source_id" in added)) throw new Error("unreachable");
    expect(added.source_id.startsWith("src-")).toBe(true);
  });

  it("ソースを編集中のシーンに追加すると、レイヤーが手前に加わる", async () => {
    fireEvent.click(button("発表資料 を編集中のシーンに追加"));
    await advance(20);
    const layers = engine.video.scene("scene-main")?.config.layers ?? [];
    expect(layers.at(-1)?.source_id).toBe("src-slides");
    expect(screen.getByRole("button", { name: "発表資料 のレイヤー" })).toBeTruthy();
  });

  it("Z-order を変えると ACK の後に並びが変わる", async () => {
    fireEvent.click(button("メイン画面 を手前へ"));
    await advance(20);
    const layers = engine.video.scene("scene-main")?.config.layers ?? [];
    expect(layers.map((l) => l.layer_id)).toEqual(["layer-main-logo", "layer-main-display"]);
  });

  it("レイヤーの移動は操作中に表示を変え、ACK で確定する", async () => {
    const logo = button("ロゴ のレイヤー");
    const before = logo.style.left;
    fireEvent.keyDown(logo, { key: "ArrowRight" });
    // 楽観的更新なので、ACK の前に表示が動く。
    expect(button("ロゴ のレイヤー").style.left).not.toBe(before);
    await advance(50);
    const layer = engine.video
      .scene("scene-main")
      ?.config.layers.find((l) => l.layer_id === "layer-main-logo");
    expect(layer?.geometry.x).toBeCloseTo(0.83, 5);
    expect(sentOf("set_video_layer_geometry").length).toBeGreaterThan(0);
    // ドラッグは revision を進めない。
    expect(engine.video.scene("scene-main")?.revision).toBe(1);
  });

  it("レイヤーの移動に ACK が来なければ、エンジンの値の表示に戻して知らせる", async () => {
    engine.setDropAcks(true);
    fireEvent.keyDown(button("ロゴ のレイヤー"), { key: "ArrowRight" });
    await advance(600);
    // 手元の値を捨て、エンジンから届いた配置を出す。
    const x = engine.video
      .scene("scene-main")
      ?.config.layers.find((l) => l.layer_id === "layer-main-logo")?.geometry.x;
    expect(button("ロゴ のレイヤー").style.left).toBe(`${(x ?? 0) * 100}%`);
    expect(
      screen.getByText("レイヤーの配置がエンジンに反映されなかったため、表示を戻しました。"),
    ).toBeTruthy();
  });

  it("番組に出していないシーンを番組に出す", async () => {
    fireEvent.click(button("資料 を番組に出す"));
    expect(engine.video.video().program_scene_id).toBe("scene-main");
    await advance(20);
    expect(engine.video.video().program_scene_id).toBe("scene-slides");
    expect(within(screen.getByRole("listitem", { name: "資料" })).getByText("番組")).toBeTruthy();
  });

  it("番組に出ているシーンは削除できない", () => {
    expect(button("メイン を削除").disabled).toBe(true);
  });

  it("ソースの削除は確認してから送る", async () => {
    fireEvent.click(button("ロゴ を削除"));
    const dialog = screen.getByRole("alertdialog");
    expect(engine.video.source("src-logo")).toBeDefined();
    fireEvent.click(within(dialog).getByRole("button", { name: "削除" }));
    await advance(20);
    expect(engine.video.source("src-logo")).toBeUndefined();
    expect(screen.queryByRole("listitem", { name: "ロゴ" })).toBeNull();
  });

  it("映像の処理が繰り返し落ちたら、起動し直すボタンを出す", async () => {
    await act(async () => engine.video.simulateProcessFailed());
    expect(screen.getByText("映像の処理: 停止（繰り返し失敗）")).toBeTruthy();
    fireEvent.click(button("映像の処理を起動し直す"));
    await advance(400);
    expect(engine.video.processState()).toBe("RUNNING");
    expect(screen.queryByRole("button", { name: "映像の処理を起動し直す" })).toBeNull();
  });

  it("ソースを見失ったらレイヤーと一覧に示す", async () => {
    await act(async () => engine.video.simulateSourceLost("src-logo"));
    const item = screen.getByRole("listitem", { name: "ロゴ" });
    expect(within(item).getByText("見失いました")).toBeTruthy();
  });

  it("一覧から選ぶは開発中と知らせるだけで、コマンドを送らない", async () => {
    const before = sent.length;
    fireEvent.click(button("ソースを追加"));
    fireEvent.click(button("一覧から選ぶ"));
    await advance(20);
    expect(sent.slice(before)).toEqual([]);
    expect(screen.getByText(/は現在開発中です/)).toBeTruthy();
  });

  it("開始と停止は先に録画イベントが届いても ACK を待つ", async () => {
    recordingAckDelay = 30;
    const canvas = screen.getByRole<HTMLSelectElement>("combobox", { name: "出力" });
    fireEvent.click(button("録画を開始"));
    expect(button("録画を開始").disabled).toBe(true);
    await advance(15);
    expect(screen.getByText("録画停止中")).toBeTruthy();
    expect(canvas.disabled).toBe(true);
    expect(sentOf("set_video_recording")).toMatchObject([
      { entity_id: "video_recorder", expected_revision: 1, recording: true },
    ]);
    await advance(30);
    expect(button("録画を停止").disabled).toBe(false);
    expect(screen.getByText(/録画中 · take-1/)).toBeTruthy();
    expect(canvas.disabled).toBe(true);

    fireEvent.click(button("録画を停止"));
    await advance(15);
    expect(button("録画を停止").disabled).toBe(true);
    expect(canvas.disabled).toBe(true);
    await advance(30);
    expect(button("録画を開始").disabled).toBe(false);
    expect(screen.getByText("保存完了", { exact: false })).toBeTruthy();
    expect(canvas.disabled).toBe(false);
    expect(sentOf("set_video_recording")).toMatchObject([
      { recording: true },
      { entity_id: "video_recorder", expected_revision: 2, recording: false },
    ]);
  });

  it("録画開始に失敗しても録画中にせず、失敗理由を画面に残す", async () => {
    await act(async () => engine.video.simulateProcessFailed());
    fireEvent.click(button("録画を開始"));
    await advance(20);
    expect(button("録画を開始").disabled).toBe(false);
    expect(screen.queryByRole("button", { name: "録画を停止" })).toBeNull();
    expect(
      within(screen.getByRole("status", { name: "録画" })).getByText(/映像の処理が止まりました/),
    ).toBeTruthy();
  });

  it("窓を閉じても録画が続き、再表示後のディスク不足で停止と理由を出す", async () => {
    fireEvent.click(button("録画を開始"));
    await advance(20);
    unmount();
    await advance(20);
    reopen();
    expect(button("録画を停止")).toBeTruthy();
    expect(sentOf("set_video_recording")).toHaveLength(1);
    await act(async () => engine.video.simulateRecordingDiskFull());
    expect(button("録画を開始")).toBeTruthy();
    expect(
      within(screen.getByRole("status", { name: "録画" })).getByText(/ディスクの空き容量が不足/),
    ).toBeTruthy();
    expect(screen.getByRole<HTMLSelectElement>("combobox", { name: "出力" }).disabled).toBe(false);
  });

  describe("映像の外部出力", () => {
    async function configure(host: string) {
      fireEvent.click(button("映像の外部出力"));
      const panel = screen.getByRole("region", { name: "映像の外部出力（SRT）" });
      fireEvent.input(within(panel).getByLabelText("宛先（ホスト名か IP アドレス）"), {
        target: { value: host },
      });
      fireEvent.click(within(panel).getByRole("button", { name: "設定を保存" }));
      await advance(20);
      fireEvent.input(within(panel).getByLabelText("passphrase（10〜79 文字）"), {
        target: { value: "correct horse battery" },
      });
      fireEvent.click(within(panel).getByRole("button", { name: "passphrase を設定" }));
      await advance(20);
      return panel;
    }

    it("宛先と passphrase がそろうまで始められず、送信中はキャンバスを変えられない", async () => {
      fireEvent.click(button("映像の外部出力"));
      const empty = screen.getByRole("region", { name: "映像の外部出力（SRT）" });
      expect(
        within(empty).getByRole<HTMLButtonElement>("button", { name: "送信を開始" }).disabled,
      ).toBe(true);
      fireEvent.click(button("映像の外部出力"));
      const panel = await configure("192.0.2.10");
      // 送った passphrase は入力欄に残さない。
      expect(
        within(panel).getByLabelText<HTMLInputElement>("passphrase（10〜79 文字）").value,
      ).toBe("");
      expect(within(panel).getByText(/passphrase は設定済みです/)).toBeTruthy();
      fireEvent.click(within(panel).getByRole("button", { name: "送信を開始" }));
      await advance(20);
      expect(within(panel).getByText("接続中")).toBeTruthy();
      await advance(800);
      expect(within(panel).getByText("送信中")).toBeTruthy();
      expect(screen.getByRole<HTMLSelectElement>("combobox", { name: "出力" }).disabled).toBe(true);
      fireEvent.click(within(panel).getByRole("button", { name: "送信を停止" }));
      await advance(20);
      expect(within(panel).getByText("停止中")).toBeTruthy();
      expect(engine.video.output.info().state).toBe("STOPPED");
      // passphrase はどのメッセージにも載せて返されない（エンジンから UI へ）。
      expect(JSON.stringify(engine.video.output.info())).not.toContain("correct horse");
    });

    it("名前を解決できない宛先は、結果と通知を出して止まる", async () => {
      const panel = await configure("nowhere.invalid");
      fireEvent.click(within(panel).getByRole("button", { name: "接続テスト" }));
      await advance(820);
      expect(within(panel).getByText("宛先の名前を解決できませんでした")).toBeTruthy();
      expect(screen.getByText(/宛先の名前を解決できませんでした。音声は続いています/)).toBeTruthy();
      expect(
        screen.getByText("宛先のホスト名を確かめてから、外部出力を開始し直してください。"),
      ).toBeTruthy();
      expect(sentOf("test_video_output")).toHaveLength(1);
    });
  });
});

describe("映像の画面（エンジンにつながる前）", () => {
  it("状態が届くまでは待っている表示を出し、コマンドを送らない", () => {
    const fresh = new FakeMixerEngine({ timers, meterIntervalMs: 0 });
    const freshSent: UiToEngineMessage[] = [];
    const send = fresh.send.bind(fresh);
    fresh.send = (m: UiToEngineMessage) => {
      freshSent.push(m);
      send(m);
    };
    unmount();
    render(
      <ProductionScreen
        client={new EngineClient(fresh, timers, "pv")}
        video={new VideoStore()}
        engineLink={new EngineLinkStore()}
        layerDrags={new OptimisticStore<VideoLayerGeometry>()}
        toasts={toasts}
        onClose={() => undefined}
      />,
    );
    expect(screen.queryByRole("button", { name: "ソースを追加" })).toBeNull();
    expect(freshSent).toEqual([]);
  });
});

describe("通知履歴", () => {
  it("あふれた通知も窓のパネルで見返せ、パネルを開いたままでも画面を操作できる", async () => {
    for (let i = 1; i <= 4; i++) act(() => void toasts.push("info", `通知 ${i}`));
    expect(screen.queryByText("通知 1")).toBeNull();

    fireEvent.click(screen.getByRole("button", { name: "通知履歴" }));
    const panel = screen.getByRole("complementary", { name: "通知履歴" });
    // 時刻の表記は実行環境のタイムゾーンで変わるので、本文だけを比べる。
    expect(
      within(panel)
        .getAllByRole("listitem")
        .map((li) => li.querySelector("span")?.textContent),
    ).toEqual(["通知 4", "通知 3", "通知 2", "通知 1"]);
    expect(panel.textContent).toContain("エンジンの状態ではない");
    expect(screen.getByRole("button", { name: "通知履歴" }).ariaPressed).toBe("true");

    // パネルは本文を覆わないので、窓の閉じるボタン（見出しの先頭）を押せる。
    const [closeWindow] = screen.getAllByRole("button", { name: "閉じる" });
    if (closeWindow === undefined) throw new Error("窓の閉じるボタンがない");
    fireEvent.click(closeWindow);
    expect(closed).toBe(1);
    fireEvent.click(within(panel).getByRole("button", { name: "閉じる" }));
    expect(screen.queryByRole("complementary", { name: "通知履歴" })).toBeNull();
  });
});
