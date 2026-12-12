// SPDX-License-Identifier: AGPL-3.0-only
// 通知履歴のパネル。UI の表示履歴であることと件数の上限を書き、通知を新しい順に並べる。
import { cleanup, fireEvent, render, screen } from "@testing-library/preact";
import { afterEach, describe, expect, it } from "vitest";
import { NotificationHistory } from "./NotificationHistory";

afterEach(cleanup);

describe("NotificationHistory", () => {
  it("エンジンの状態ではなくこの窓の表示履歴であることと、残す件数の上限を書く", () => {
    render(<NotificationHistory items={[]} limit={100} onClose={() => undefined} />);
    const panel = screen.getByRole("complementary", { name: "通知履歴" });
    expect(panel.textContent).toContain(
      "この窓で表示した通知の控えです。エンジンの状態ではないため、窓を閉じると消えます。新しい順に 100 件まで残します。",
    );
    expect(panel.textContent).toContain("通知はありません。");
  });

  it("渡された順に通知を並べ、閉じるボタンで知らせる", () => {
    let closed = 0;
    render(
      <NotificationHistory
        items={[
          { id: 2, severity: "warning", text: "新しい", createdAt: 0 },
          { id: 1, severity: "info", text: "古い", createdAt: 0 },
        ]}
        limit={100}
        onClose={() => (closed += 1)}
      />,
    );
    const texts = screen
      .getAllByRole("listitem")
      .map((li) => li.querySelector("span")?.textContent);
    expect(texts).toEqual(["新しい", "古い"]);
    fireEvent.click(screen.getByRole("button", { name: "閉じる" }));
    expect(closed).toBe(1);
  });
});
