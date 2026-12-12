// SPDX-License-Identifier: AGPL-3.0-only
// トーストの表示。対処案があるときは本文の下に添えることを確かめる。
import { cleanup, render, screen } from "@testing-library/preact";
import { afterEach, describe, expect, it } from "vitest";
import { ToastStack } from "./ToastStack";

afterEach(cleanup);

describe("ToastStack", () => {
  it("対処案があるときだけ、本文の下に添える", () => {
    render(
      <ToastStack
        toasts={[
          {
            id: 1,
            severity: "error",
            text: "親機に接続できません",
            hint: "回線を確かめてください。",
          },
          { id: 2, severity: "info", text: "招待をコピーしました。" },
        ]}
        rightInset={0}
        onDismiss={() => undefined}
      />,
    );
    expect(screen.getByRole("alert").textContent).toContain(
      "親機に接続できません回線を確かめてください。",
    );
    expect(screen.getByRole("status").querySelector(".toast__hint")).toBeNull();
  });
});
