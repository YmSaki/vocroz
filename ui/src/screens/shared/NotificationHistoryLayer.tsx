// SPDX-License-Identifier: AGPL-3.0-only
// トーストのストアを購読して通知履歴のパネルを出す Container。親機の各画面と子機の画面で使う。
// 別の窓で開いた画面（ルーティング、メディア、映像）は窓ごとにトーストのストアを持つので、
// その窓であふれた通知や消えた通知は、その窓のパネルで見返す。

import type { ComponentChildren } from "preact";
import { NotificationHistory } from "../../components/toast/NotificationHistory";
import { kMaxToastHistory, type ToastStore } from "../../state/toast-store";
import { useStore } from "../../state/use-store";
import "./NotificationHistoryLayer.css";

/** 通知履歴のパネルの props。 */
export interface NotificationHistoryLayerProps {
  toasts: ToastStore;
  /** パネルを閉じるとき。 */
  onClose: () => void;
}

/** トーストのストアを購読して通知履歴のパネルを出す。 */
export function NotificationHistoryLayer({ toasts, onClose }: NotificationHistoryLayerProps) {
  const state = useStore(toasts);
  return <NotificationHistory items={state.history} limit={kMaxToastHistory} onClose={onClose} />;
}

/** 通知履歴のパネルを本文の右に並べる枠の props。 */
export interface HistorySideBySideProps extends NotificationHistoryLayerProps {
  /** パネルを開いているか。 */
  open: boolean;
  /** 本文。枠の残りの幅を使う。 */
  children: ComponentChildren;
}

/**
 * 本文の右に通知履歴のパネルを並べる。パネルは本文を覆わず、本文の幅を詰めて並ぶので、
 * 開いたままでも画面の操作を続けられる（非モーダル）。
 */
export function HistorySideBySide({ toasts, open, onClose, children }: HistorySideBySideProps) {
  return (
    <div class="history-side-by-side">
      {children}
      {open ? <NotificationHistoryLayer toasts={toasts} onClose={onClose} /> : null}
    </div>
  );
}
