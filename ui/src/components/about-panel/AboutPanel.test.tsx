// SPDX-License-Identifier: AGPL-3.0-only
// 「このアプリについて」のパネル: バージョン、ライセンス、ソースの入手先、第三者のライセンス文を表示する。
import { fireEvent, render, screen } from "@testing-library/preact";
import { describe, expect, it, vi } from "vitest";
import { AboutPanel } from "./AboutPanel";

describe("AboutPanel", () => {
  it("バージョン、AGPL、ソースの入手先とリビジョン、ライセンス文を表示する", () => {
    render(
      <AboutPanel
        version="0.1.0"
        sourceUrl="https://example.invalid/vocroz"
        sourceRevision="0123abcd"
        notices={{ status: "loaded", text: "Preact 10.29.8\nMIT License" }}
        onClose={() => {}}
      />,
    );
    const panel = screen.getByRole("complementary", { name: "このアプリについて" });
    expect(panel.textContent).toContain("0.1.0");
    expect(panel.textContent).toContain("AGPL-3.0-only");
    expect(screen.getByRole("textbox", { name: "ソースコード" })).toHaveProperty(
      "value",
      "https://example.invalid/vocroz",
    );
    expect(panel.textContent).toContain("0123abcd");
    expect(screen.getByLabelText("第三者のソフトウェアのライセンス").textContent).toContain(
      "MIT License",
    );
  });

  it("分からない値は（不明）とし、リビジョンがなければ行を出さない", () => {
    render(
      <AboutPanel
        version={undefined}
        sourceUrl={undefined}
        sourceRevision={undefined}
        notices={{ status: "loading" }}
        onClose={() => {}}
      />,
    );
    expect(screen.getByRole("textbox", { name: "ソースコード" })).toHaveProperty(
      "value",
      "（不明）",
    );
    expect(screen.queryByText("リビジョン")).toBeNull();
    expect(screen.getByRole("status").textContent).toContain("読み込んでいます");
  });

  it("読み込めなかったときは同梱のファイルを案内し、閉じるボタンで閉じる", () => {
    const onClose = vi.fn();
    render(
      <AboutPanel
        version="0.1.0"
        sourceUrl="https://example.invalid/vocroz"
        sourceRevision={undefined}
        notices={{ status: "failed" }}
        onClose={onClose}
      />,
    );
    expect(screen.getByRole("alert").textContent).toContain("THIRD-PARTY-NOTICES.txt");
    fireEvent.click(screen.getByRole("button", { name: "閉じる" }));
    expect(onClose).toHaveBeenCalledTimes(1);
  });
});
