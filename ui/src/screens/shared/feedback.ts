// SPDX-License-Identifier: AGPL-3.0-only
// 操作の結果やエンジンからの通知を、トーストに変換する処理。親機と子機の両方の画面で使う。

import { isMessageKey, t, type MessageKey } from "../../i18n/i18n";
import type { CommandResult, EngineClient } from "../../ipc/engine-client";
import type { PluginsInfo } from "../../ipc/messages";
import type { OptimisticStore } from "../../state/optimistic-store";
import type { PluginStore } from "../../state/plugin-store";
import type { ToastStore } from "../../state/toast-store";

/**
 * エラーコードをローカライズ済みの文言にする。未知のコードはコード付きの汎用の文言にする。
 * @param code エンジンが返したエラーコード
 */
export function errorText(code: string): string {
  const key = `error.${code}`;
  return isMessageKey(key) ? t(key) : t("error.unknown", { code });
}

/**
 * エラーコードに添える対処案（利用者が次に何をすればよいかの一文）を返す。
 * 原因の文だけでは次の手が分からず、本番中に操作が止まるため、すべてのコードに対処案を用意する。
 * 未知のコードには汎用の対処案を返す。
 * @param code エンジンが返したエラーコード
 */
export function errorHint(code: string): string {
  const key = `error_hint.${code}`;
  return isMessageKey(key) ? t(key) : t("error_hint.unknown");
}

/**
 * エラーの原因と対処案を 2 行にまとめる。ストリップやステータス帯のように、
 * 原因を短く出してツールチップで詳しく見せる場所に使う。
 * @param code エンジンが返したエラーコード
 */
export function errorDetail(code: string): string {
  return `${errorText(code)}\n${errorHint(code)}`;
}

/**
 * エンジンからの通知に添える対処案を返す。未知のコードには汎用の対処案を返す。
 * @param code 通知の種別
 * @param params 文言に埋め込む値（参加者名など）
 */
export function noticeHint(code: string, params: Readonly<Record<string, string>> = {}): string {
  const key = `notice_hint.${code}`;
  return isMessageKey(key) ? t(key, params) : t("notice_hint.unknown");
}

/**
 * 離散コマンドが失敗したときに、対処案を添えたエラーのトーストを出す。成功したときは何もしない
 * （表示はエンジンから届く状態で更新される）。
 * @param result コマンドの結果
 * @param toasts トーストのストア
 */
export function reportCommandResult(result: CommandResult, toasts: ToastStore): void {
  if (result.ok) return;
  toasts.push(
    "error",
    t("toast.command_failed", { reason: errorText(result.error_code) }),
    errorHint(result.error_code),
  );
}

/**
 * 開発中の機能が押されたときのトーストを出す。ウィンドウも状態も変えない。
 * @param featureKey 機能名の文字列リソースのキー
 * @param toasts トーストのストア
 */
export function notifyPlanned(featureKey: MessageKey, toasts: ToastStore): void {
  toasts.push("info", t("toast.planned", { feature: t(featureKey) }));
}

/**
 * 連続値の ACK が期限内に来なかったとき、楽観的な表示を戻して警告を出すようにつなぐ。
 * ACK がそろったときは、操作が終わっていれば楽観的な表示を外す。
 * @param client エンジンのクライアント
 * @param optimistic 楽観的更新のストア
 * @param toasts トーストのストア
 * @returns つなぎを外す関数
 */
export function connectContinuousFeedback(
  client: EngineClient,
  optimistic: OptimisticStore,
  toasts: ToastStore,
): () => void {
  return client.onContinuousOutcome((entityId, outcome) => {
    switch (outcome) {
      case "settled":
        optimistic.settle(entityId);
        return;
      case "timeout":
        optimistic.revert(entityId);
        toasts.push("warning", t("toast.gain_not_applied"));
        return;
    }
  });
}

/**
 * エンジンからの通知（notice）を、対処案を添えてトーストで表示するようにつなぐ。
 * @param client エンジンのクライアント
 * @param toasts トーストのストア
 * @returns つなぎを外す関数
 */
export function connectNotices(client: EngineClient, toasts: ToastStore): () => void {
  return client.subscribe((message) => {
    if (message.type !== "notice") return;
    const key = `notice.${message.code}`;
    const text = isMessageKey(key)
      ? t(key, message.params)
      : t("notice.unknown", { code: message.code });
    toasts.push(message.severity, text, noticeHint(message.code, message.params));
  });
}

/**
 * プラグインの失敗をトーストで知らせるようにつなぐ。エンジンは失敗を一度だけのイベントではなく状態として
 * 送るので、前の状態と比べて新しく失敗した挿入と、新しくスキャンから外したファイルだけを知らせる
 * （docs/adr/0041-plugin-editor-and-failure-notice.md）。最初に届いた状態は比べる相手がないので知らせない。
 * 接続した時点の失敗は、ルーティング画面の挿入の状態で分かる。
 * @param plugins プラグインの状態のストア
 * @param toasts トーストのストア
 * @param nameOf 挿入の表示名（プラグインの名前）
 * @returns つなぎを外す関数
 */
export function connectPluginNotices(
  plugins: PluginStore,
  toasts: ToastStore,
  nameOf: (insertId: string) => string,
): () => void {
  let previous: PluginsInfo | null = plugins.get().info;
  return plugins.subscribe(() => {
    const info = plugins.get().info;
    if (info === null || info === previous) return;
    const before = previous;
    previous = info;
    if (before === null) return;
    for (const insert of info.inserts) {
      if (insert.state !== "FAILED") continue;
      const was = before.inserts.find((i) => i.entity_id === insert.entity_id);
      if (was?.state === "FAILED") continue;
      toasts.push("warning", t("toast.plugin_failed", { name: nameOf(insert.entity_id) }));
    }
    const known = new Set(before.blocked.map((b) => b.path));
    const added = info.blocked.filter((b) => !known.has(b.path)).length;
    if (added > 0) toasts.push("warning", t("toast.plugin_blocked", { count: added }));
  });
}
