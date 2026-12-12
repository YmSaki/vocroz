// SPDX-License-Identifier: AGPL-3.0-only
// レイヤーの台。枠をドラッグで動かし、角で大きさを変え、矢印キーでも動かす。値は知らせるだけで、
// 表示は呼び出し側が渡す配置で決まる（楽観的更新は呼び出し側が行う）。
import { fireEvent, render, screen } from "@testing-library/preact";
import { describe, expect, it, vi } from "vitest";
import { kFullCanvasGeometry } from "../../utils/layer-geometry";
import { LayerStage, type StageLayer } from "./LayerStage";

const layers: StageLayer[] = [
  { id: "layer-a", label: "画面", geometry: kFullCanvasGeometry },
  {
    id: "layer-b",
    label: "ロゴ",
    geometry: { ...kFullCanvasGeometry, x: 0.75, y: 0.75, width: 0.25, height: 0.25 },
    warning: true,
  },
];

function renderStage(overrides: Partial<Parameters<typeof LayerStage>[0]> = {}) {
  const props = {
    aspect: 16 / 9,
    layers,
    selectedId: null,
    label: "台",
    onSelect: vi.fn(),
    onChange: vi.fn(),
    onCommit: vi.fn(),
    ...overrides,
  };
  render(<LayerStage {...props} />);
  // jsdom は大きさを計算しないので、台を 400×225 px として扱わせる。
  const stage = screen.getByRole("group", { name: "台" });
  stage.getBoundingClientRect = () => ({ width: 400, height: 225 }) as DOMRect;
  return props;
}

describe("LayerStage", () => {
  it("奥から手前の順に重ね、位置と大きさを割合で置く", () => {
    renderStage();
    const logo = screen.getByRole("button", { name: "ロゴ のレイヤー" });
    expect(logo.style.left).toBe("75%");
    expect(logo.style.width).toBe("25%");
    expect(logo.style.zIndex).toBe("2");
    expect(logo.classList).toContain("layer-stage__layer--warning");
  });

  it("枠をドラッグして動かし、操作中と終わりに配置を知らせる", () => {
    const props = renderStage();
    const screenLayer = screen.getByRole("button", { name: "画面 のレイヤー" });
    fireEvent.pointerDown(screenLayer, { pointerId: 1, button: 0, clientX: 100, clientY: 100 });
    expect(props.onSelect).toHaveBeenCalledWith("layer-a");
    fireEvent.pointerMove(screenLayer, { pointerId: 1, clientX: 140, clientY: 145 });
    expect(props.onChange).toHaveBeenLastCalledWith(
      "layer-a",
      expect.objectContaining({ x: 0.1, y: 0.2, width: 1, height: 1 }),
    );
    fireEvent.pointerUp(screenLayer, { pointerId: 1, clientX: 140, clientY: 145 });
    expect(props.onCommit).toHaveBeenCalledWith(
      "layer-a",
      expect.objectContaining({ x: 0.1, y: 0.2 }),
    );
  });

  it("右下の角をドラッグして大きさを変える", () => {
    const props = renderStage();
    const handle = screen.getByLabelText("ロゴ の大きさ");
    fireEvent.pointerDown(handle, { pointerId: 2, button: 0, clientX: 400, clientY: 225 });
    fireEvent.pointerMove(handle, { pointerId: 2, clientX: 300, clientY: 225 });
    fireEvent.pointerUp(handle, { pointerId: 2 });
    expect(props.onCommit).toHaveBeenCalledWith(
      "layer-b",
      expect.objectContaining({ x: 0.75, width: 0.01, height: 0.25 }),
    );
  });

  it("つかんだだけで動かさなければ何も送らない", () => {
    const props = renderStage();
    const logo = screen.getByRole("button", { name: "ロゴ のレイヤー" });
    fireEvent.pointerDown(logo, { pointerId: 3, button: 0, clientX: 10, clientY: 10 });
    fireEvent.pointerUp(logo, { pointerId: 3 });
    expect(props.onSelect).toHaveBeenCalledWith("layer-b");
    expect(props.onCommit).not.toHaveBeenCalled();
  });

  it("矢印キーで 1%、Shift で 10% 動かす", () => {
    const props = renderStage({ selectedId: "layer-a" });
    const screenLayer = screen.getByRole("button", { name: "画面 のレイヤー" });
    fireEvent.keyDown(screenLayer, { key: "ArrowRight" });
    expect(props.onCommit).toHaveBeenLastCalledWith(
      "layer-a",
      expect.objectContaining({ x: 0.01 }),
    );
    fireEvent.keyDown(screenLayer, { key: "ArrowDown", shiftKey: true });
    expect(props.onCommit).toHaveBeenLastCalledWith("layer-a", expect.objectContaining({ y: 0.1 }));
  });

  it("操作できないときは動かさない", () => {
    const props = renderStage({ disabled: true });
    const screenLayer = screen.getByRole("button", { name: "画面 のレイヤー" });
    fireEvent.keyDown(screenLayer, { key: "ArrowRight" });
    fireEvent.pointerDown(screenLayer, { pointerId: 1, button: 0, clientX: 0, clientY: 0 });
    fireEvent.pointerMove(screenLayer, { pointerId: 1, clientX: 50, clientY: 0 });
    expect(props.onChange).not.toHaveBeenCalled();
  });
});
