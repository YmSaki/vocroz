// SPDX-License-Identifier: AGPL-3.0-only
// 操作の結果とエンジンからの通知をトーストに変換する処理のテスト。
// エラーコードと通知には、次に何をすればよいかの対処案が必ず添えられることを確かめる。
// プラグインの失敗の通知は、エンジンが失敗を状態として送るので、新しく失敗したものだけをトーストにする。
import { afterEach, describe, expect, it } from "vitest";
import en from "../../i18n/en.json";
import ja from "../../i18n/ja.json";
import { setLocale } from "../../i18n/i18n";
import { EngineClient } from "../../ipc/engine-client";
import type { EngineToUiMessage, ErrorCode, PluginsInfo } from "../../ipc/messages";
import type { MessageListener, Transport } from "../../ipc/transport";
import { PluginStore } from "../../state/plugin-store";
import { ToastStore } from "../../state/toast-store";
import { FakeTimers } from "../../utils/fake-timers";
import {
  connectNotices,
  connectPluginNotices,
  errorDetail,
  errorHint,
  errorText,
  noticeHint,
  reportCommandResult,
} from "./feedback";

/**
 * UI が表示するエラーコードの一覧。エンジンのコード（ErrorCode）と、UI が応答待ちの期限切れに使う TIMEOUT。
 * Record で書くので、ErrorCode にコードを足したのにここを直し忘れると型検査で止まる。
 */
const kDisplayedErrorCodes: Record<ErrorCode | "TIMEOUT", true> = {
  TIMEOUT: true,
  REJECTED: true,
  INVITE_EXPIRED: true,
  INVITE_REVOKED: true,
  INVITE_INVALID: true,
  UNREACHABLE: true,
  RECONNECT_TIMEOUT: true,
  SESSION_ENDED: true,
  REVISION_CONFLICT: true,
  NOT_FOUND: true,
  INVALID_STATE: true,
  ENGINE_ERROR: true,
  DEVICE_UNAVAILABLE: true,
  INVITE_UNVERIFIABLE: true,
  HOST_KEY_MISMATCH: true,
};

/** 文字列リソースのうち、prefix で始まるキーの残りの部分（コード）の一覧。 */
function codesWithPrefix(resource: Record<string, string>, prefix: string): string[] {
  return Object.keys(resource)
    .filter((key) => key.startsWith(prefix))
    .map((key) => key.slice(prefix.length));
}

/** エンジンからのメッセージを手で流し込むための経路。 */
class ManualTransport implements Transport {
  private listener: MessageListener | undefined;
  send(): void {}
  subscribe(listener: MessageListener): () => void {
    this.listener = listener;
    return () => undefined;
  }
  deliver(message: EngineToUiMessage): void {
    this.listener?.(message);
  }
}

afterEach(() => setLocale("ja"));

describe("エラーコードの対処案", () => {
  it("すべてのエラーコードに、原因の文と対処案が日本語と英語でそろっている", () => {
    for (const code of Object.keys(kDisplayedErrorCodes)) {
      for (const resource of [ja, en] as Record<string, string>[]) {
        expect(resource[`error.${code}`], code).toBeTruthy();
        expect(resource[`error_hint.${code}`], code).toBeTruthy();
      }
    }
    expect(ja["error_hint.unknown"]).toBeTruthy();
  });

  it("対処案は、文字列リソースにある原因の文と 1 対 1 に対応する", () => {
    expect(codesWithPrefix(ja, "error_hint.").sort()).toEqual(codesWithPrefix(ja, "error.").sort());
  });

  it("コードから対処案を引き、未知のコードには汎用の対処案を返す", () => {
    expect(errorHint("INVITE_EXPIRED")).toBe("親機に新しい招待 URL を発行してもらってください。");
    expect(errorHint("NO_SUCH_CODE")).toBe(ja["error_hint.unknown"]);
    setLocale("en");
    expect(errorHint("INVITE_EXPIRED")).toBe("Ask the host for a new invite URL.");
  });

  it("NAT 越えが成立しないときは、ポートの開放、IPv6、別の回線での再試行を案内する", () => {
    const hint = errorHint("UNREACHABLE");
    expect(hint).toContain("ポートを開放");
    expect(hint).toContain("IPv6");
    expect(hint).toContain("別の回線");
  });

  it("ツールチップ向けに、原因と対処案を 2 行にまとめる", () => {
    expect(errorDetail("NOT_FOUND")).toBe(`${errorText("NOT_FOUND")}\n${errorHint("NOT_FOUND")}`);
  });

  it("コマンドが失敗したら、対処案を添えたエラーのトーストを出し、成功したら何も出さない", () => {
    const toasts = new ToastStore(new FakeTimers(), () => 0);
    reportCommandResult({ ok: true, applied_revision: 3 }, toasts);
    expect(toasts.get().history).toHaveLength(0);

    reportCommandResult({ ok: false, error_code: "REVISION_CONFLICT" }, toasts);
    expect(toasts.get().history[0]).toMatchObject({
      severity: "error",
      text: "操作を適用できませんでした: ほかの操作と重なりました",
      hint: "画面の表示を確かめてから、もう一度操作してください。",
    });
  });
});

describe("通知の対処案", () => {
  it("すべての通知に、対処案が日本語と英語でそろっている", () => {
    const codes = codesWithPrefix(ja, "notice.");
    expect(codes.length).toBeGreaterThan(0);
    for (const code of codes) {
      for (const resource of [ja, en] as Record<string, string>[]) {
        expect(resource[`notice_hint.${code}`], code).toBeTruthy();
      }
    }
    expect(codesWithPrefix(ja, "notice_hint.").sort()).toEqual(codes.sort());
  });

  it("エンジンの通知を、値を埋め込んだ対処案と一緒にトーストにする", () => {
    const transport = new ManualTransport();
    const toasts = new ToastStore(new FakeTimers(), () => 0);
    connectNotices(new EngineClient(transport, new FakeTimers()), toasts);

    transport.deliver({
      type: "notice",
      severity: "warning",
      code: "packet_loss",
      params: { name: "Vo 佐藤" },
    });
    expect(toasts.get().history[0]).toMatchObject({
      severity: "warning",
      text: "Vo 佐藤 さんの音声でパケットの欠損が増えています。",
      hint: "Vo 佐藤 さんに、有線の回線に切り替えるか、ほかの通信を止めてもらってください。",
    });

    transport.deliver({ type: "notice", severity: "info", code: "brand_new", params: {} });
    expect(toasts.get().history[0]).toMatchObject({
      text: "エンジンからの通知（brand_new）",
      hint: noticeHint("brand_new"),
    });
    expect(noticeHint("brand_new")).toBe(ja["notice_hint.unknown"]);
  });
});

function info(patch: Partial<PluginsInfo>): PluginsInfo {
  return {
    entity_id: "plugins",
    revision: 1,
    scanning: false,
    catalog_generation: 1,
    catalog_size: 0,
    blocked: [],
    inserts: [],
    ...patch,
  };
}

describe("connectPluginNotices", () => {
  it("新しく失敗した挿入と、新しく外したファイルだけを知らせ、最初の状態では知らせない", () => {
    const plugins = new PluginStore();
    const toasts = new ToastStore(new FakeTimers(), () => 0);
    connectPluginNotices(plugins, toasts, (id) => `名前-${id}`);
    const failed = {
      entity_id: "fx-1",
      state: "FAILED" as const,
      failure: "NOT_FOUND" as const,
      trusted: false,
    };

    plugins.apply({ type: "plugins_updated", plugins: info({ inserts: [failed] }) });
    expect(toasts.get().history).toHaveLength(0);

    const ready = { entity_id: "fx-2", state: "READY" as const, failure: null, trusted: false };
    plugins.apply({ type: "plugins_updated", plugins: info({ inserts: [failed, ready] }) });
    expect(toasts.get().history).toHaveLength(0);

    const crashed = { ...ready, state: "FAILED" as const, failure: "PROCESSING_FAILED" as const };
    plugins.apply({ type: "plugins_updated", plugins: info({ inserts: [failed, crashed] }) });
    expect(toasts.get().history.map((t) => t.text)).toEqual([
      "名前-fx-2 が止まりました。その経路は無音にしています。読み込み直すまで音は戻りません。",
    ]);

    plugins.apply({
      type: "plugins_updated",
      plugins: info({
        inserts: [failed, crashed],
        blocked: [{ path: "a.vst3", reason: "CRASHED" }],
      }),
    });
    expect(toasts.get().history[0]?.text).toBe(
      "1 個のプラグインファイルを、スキャンで問題があったため外しました。",
    );
  });
});
