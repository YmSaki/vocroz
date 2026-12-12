// SPDX-License-Identifier: AGPL-3.0-only
// 第三者のライセンス文の読み込み: 同梱するファイルと同じものを表示し、開いたときだけ読む。
import { act, render, screen } from "@testing-library/preact";
import { describe, expect, it, vi } from "vitest";
import components from "../../../../licenses/components.json";
import { loadThirdPartyNotices, useThirdPartyNotices } from "./third-party-notices";

function Probe({ open, load }: { open: boolean; load: () => Promise<string> }) {
  const state = useThirdPartyNotices(open, load);
  return <p data-testid="state">{state.status === "loaded" ? state.text : state.status}</p>;
}

describe("loadThirdPartyNotices", () => {
  it("一覧のすべてのコンポーネントのライセンス文を含むファイルを読む", async () => {
    const text = await loadThirdPartyNotices();
    for (const component of components.components) {
      expect(text, component.id).toContain(component.name);
    }
  });
});

describe("useThirdPartyNotices", () => {
  it("開くまで読まず、一度読んだら閉じて開き直しても読み直さない", async () => {
    const load = vi.fn(() => Promise.resolve("notices"));
    const view = render(<Probe open={false} load={load} />);
    expect(load).not.toHaveBeenCalled();
    view.rerender(<Probe open={true} load={load} />);
    await act(async () => {});
    expect(screen.getByTestId("state").textContent).toBe("notices");
    view.rerender(<Probe open={false} load={load} />);
    view.rerender(<Probe open={true} load={load} />);
    await act(async () => {});
    expect(load).toHaveBeenCalledTimes(1);
  });

  it("読めなければ failed にし、開き直すと読み直す", async () => {
    const load = vi.fn(() => Promise.reject(new Error("x")));
    const view = render(<Probe open={true} load={load} />);
    await act(async () => {});
    expect(screen.getByTestId("state").textContent).toBe("failed");
    view.rerender(<Probe open={false} load={load} />);
    view.rerender(<Probe open={true} load={load} />);
    await act(async () => {});
    expect(load).toHaveBeenCalledTimes(2);
  });
});
