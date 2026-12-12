// SPDX-License-Identifier: AGPL-3.0-only
import { describe, expect, it } from "vitest";
import { readLaunchConfig } from "./launch-config";

describe("readLaunchConfig", () => {
  it("指定がなければ親機モードにする", () => {
    expect(readLaunchConfig(undefined, "")).toEqual({
      mode: "host",
      lang: undefined,
      invite: undefined,
      screen: "main",
      requestPrefix: undefined,
      build: { version: undefined, sourceUrl: undefined, sourceRevision: undefined },
    });
  });

  it("JUCE の初期化データを URL のクエリより優先し、配列の値も読む", () => {
    const config = readLaunchConfig({ mode: ["client"], join: "7KQ2-M9XD" }, "?mode=host&lang=en");
    expect(config).toEqual({
      mode: "client",
      lang: "en",
      invite: "7KQ2-M9XD",
      screen: "main",
      requestPrefix: undefined,
      build: { version: undefined, sourceUrl: undefined, sourceRevision: undefined },
    });
  });

  it("ルーティングの窓の画面と request_id の接頭辞を読む", () => {
    const config = readLaunchConfig({ screen: "routing", request_prefix: "rt" }, "");
    expect(config.screen).toBe("routing");
    expect(config.requestPrefix).toBe("rt");
    expect(readLaunchConfig(undefined, "?screen=other").screen).toBe("main");
  });

  it("メディアの窓の画面と request_id の接頭辞を読む", () => {
    const config = readLaunchConfig({ screen: "media", request_prefix: "md" }, "");
    expect(config.screen).toBe("media");
    expect(config.requestPrefix).toBe("md");
    expect(readLaunchConfig(undefined, "?screen=media").screen).toBe("media");
  });

  it("映像の窓（Production Editor）の画面と request_id の接頭辞を読む", () => {
    const config = readLaunchConfig({ screen: "production", request_prefix: "pv" }, "");
    expect(config.screen).toBe("production");
    expect(config.requestPrefix).toBe("pv");
    expect(readLaunchConfig(undefined, "?screen=production").screen).toBe("production");
  });

  it("不正なモードは親機モードにする", () => {
    expect(readLaunchConfig(undefined, "?mode=other").mode).toBe("host");
  });

  it("ビルド時のバージョンとソースの入手先を読み、空のリビジョンは undefined にする", () => {
    const config = readLaunchConfig(
      { version: "0.1.0", source_url: "https://example.invalid/vocroz", source_revision: "" },
      "",
    );
    expect(config.build).toEqual({
      version: "0.1.0",
      sourceUrl: "https://example.invalid/vocroz",
      sourceRevision: undefined,
    });
  });
});
