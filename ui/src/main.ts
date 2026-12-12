// SPDX-License-Identifier: AGPL-3.0-only
// UI のエントリポイント。
// ネイティブ側から受け取ったモードで画面を選び、IPC クライアントとストアをつないでマウントする。
// JUCE の WebBrowserComponent の外（ブラウザでの開発時）では、開発用のフェイクエンジンにつなぐ。

import { h, render } from "preact";
import { detectLocale, setLocale } from "./i18n/i18n";
import { EngineClient } from "./ipc/engine-client";
import { findJuce, JuceTransport } from "./ipc/juce-transport";
import { JuceWindowControl } from "./ipc/juce-window";
import { readLaunchConfig, type UiMode } from "./ipc/launch-config";
import type { VideoLayerGeometry } from "./ipc/messages";
import type { Transport } from "./ipc/transport";
import { ClientScreen } from "./screens/client/ClientScreen";
import { MixerScreen } from "./screens/mixer/MixerScreen";
import { MediaScreen } from "./screens/media/MediaScreen";
import { connectLayerGeometryFeedback } from "./screens/production/layer-feedback";
import { ProductionScreen } from "./screens/production/ProductionScreen";
import { RoutingScreen } from "./screens/routing/RoutingScreen";
import {
  connectContinuousFeedback,
  connectNotices,
  connectPluginNotices,
} from "./screens/shared/feedback";
import { ClientStore } from "./state/client-store";
import { EngineLinkStore } from "./state/engine-link-store";
import { InviteStore } from "./state/invite-store";
import { LinkStatsStore } from "./state/link-stats-store";
import { MeterStore } from "./state/meter-store";
import { MixerStore } from "./state/mixer-store";
import { OptimisticStore } from "./state/optimistic-store";
import { PluginStore } from "./state/plugin-store";
import { ToastStore } from "./state/toast-store";
import { DiagnosticsStore } from "./state/diagnostics-store";
import { UpdateStore } from "./state/update-store";
import { VideoStore } from "./state/video-store";
import { suppressDefaultContextMenu } from "./utils/context-menu";
import "./theme.css";

/**
 * フェイクエンジンを作る。本番の成果物に含めないよう、必要なときだけ読み込む。
 * 開発時はブラウザのコンソールから window.vocrozFake で異常系を再現できる。
 */
async function createFakeTransport(mode: UiMode): Promise<Transport> {
  const engine =
    mode === "client"
      ? new (await import("./ipc/fake-engine/fake-client-engine")).FakeClientEngine()
      : new (await import("./ipc/fake-engine/fake-mixer-engine")).FakeMixerEngine();
  (window as unknown as { vocrozFake: unknown }).vocrozFake = engine;
  return engine;
}

async function main(): Promise<void> {
  const juce = findJuce();
  const config = readLaunchConfig(juce?.initialisationData, window.location.search);
  setLocale(detectLocale(config.lang, navigator.languages));
  document.documentElement.dataset["mode"] = config.mode;
  // WebView の中では既定のコンテキストメニューを出さない。ブラウザでの開発時は、検証ツールを
  // 右クリックから開けるよう残す（Debug のビルドの WebView では F12 で DevTools を開ける）。
  if (juce !== undefined) suppressDefaultContextMenu(document);

  const transport =
    juce !== undefined ? new JuceTransport(juce.backend) : await createFakeTransport(config.mode);
  const client = new EngineClient(transport, undefined, config.requestPrefix);
  const meters = new MeterStore();
  const optimistic = new OptimisticStore();
  const toasts = new ToastStore();
  // 更新の状態は親機と子機の両方で、remote-pa から届く（docs/adr/0013-installer-and-updater.md）。
  const updates = new UpdateStore();
  // 診断レポートの状態も同じく remote-pa から届く（docs/adr/0061-diagnostic-report-from-ui.md）。
  const diagnostics = new DiagnosticsStore();
  connectContinuousFeedback(client, optimistic, toasts);
  connectNotices(client, toasts);
  client.subscribe((message) => {
    if (message.type === "meters") meters.apply(message);
    updates.apply(message);
    diagnostics.apply(message);
  });

  const root = document.getElementById("app");
  if (root === null) return;
  if (config.mode === "client") {
    const store = new ClientStore();
    const invites = new InviteStore();
    client.subscribe((message) => {
      store.apply(message);
      invites.apply(message);
    });
    render(
      h(ClientScreen, {
        client,
        store,
        optimistic,
        meters,
        toasts,
        updates,
        diagnostics,
        initialInvite: config.invite,
        invites,
        build: config.build,
      }),
      root,
    );
  } else {
    const store = new MixerStore();
    // UI ホストがエンジンを失ったことを知らせたら、各画面は古い状態の代わりに停止の表示を出す
    // （docs/adr/0052-engine-lost-and-unclean-exit.md）。
    const engineLink = new EngineLinkStore();
    const linkStats = new LinkStatsStore();
    const plugins = new PluginStore();
    // 映像の状態は映像の画面（Production Editor）だけが使う（docs/adr/0046-video-architecture.md）。
    const video = new VideoStore();
    const layerDrags = new OptimisticStore<VideoLayerGeometry>();
    connectLayerGeometryFeedback(client, layerDrags, toasts);
    client.subscribe((message) => {
      store.apply(message);
      engineLink.apply(message);
      plugins.apply(message);
      video.apply(message);
      if (message.type === "link_stats") linkStats.apply(message);
    });
    // JUCE 上では、ルーティング画面、メディア画面、映像の画面は別の窓で開く
    // （docs/adr/0038-routing-window.md、docs/adr/0043-recording-and-media-player.md、
    // docs/adr/0046-video-architecture.md）。窓はネイティブ側が開き、その窓の UI は
    // screen=routing、screen=media か screen=production で起動して自分でエンジンの状態を受け取る。
    const windows = juce !== undefined ? new JuceWindowControl(juce.backend) : undefined;
    if (windows !== undefined && config.screen === "media") {
      render(
        h(MediaScreen, {
          client,
          store,
          engineLink,
          toasts,
          onClose: () => windows.close(),
          inOwnWindow: true,
        }),
        root,
      );
      client.hello();
      return;
    }
    if (windows !== undefined && config.screen === "production") {
      render(
        h(ProductionScreen, {
          client,
          video,
          engineLink,
          layerDrags,
          toasts,
          onClose: () => windows.close(),
          inOwnWindow: true,
        }),
        root,
      );
      client.hello();
      return;
    }
    if (windows !== undefined && config.screen === "routing") {
      render(
        h(RoutingScreen, {
          client,
          store,
          engineLink,
          plugins,
          optimistic,
          toasts,
          onClose: () => windows.close(),
          inOwnWindow: true,
        }),
        root,
      );
      client.hello();
      return;
    }
    // プラグインの失敗はミキサーの窓で知らせる。ルーティングの窓でも知らせると、2 つの窓に同じ通知が出るため。
    connectPluginNotices(plugins, toasts, (insertId) => {
      // 音源（VSTi）も挿入と同じ読み込みの状態を持つので、同じ通知を出す。
      const applied = store.get()?.routing.applied;
      const slot =
        applied?.inserts.find((i) => i.entity_id === insertId) ??
        applied?.instruments.find((i) => i.entity_id === insertId);
      if (slot === undefined) return insertId;
      return plugins.find(slot.plugin_id)?.name ?? slot.plugin_id;
    });
    // ブラウザでの開発時は窓を開けないので、同じ窓で切り替える。
    // ストアは画面をまたいで共有するので、切り替えてもエンジンの状態を取り直さない。
    const showMixer = (): void =>
      render(
        h(MixerScreen, {
          client,
          store,
          engineLink,
          optimistic,
          meters,
          linkStats,
          toasts,
          updates,
          diagnostics,
          plugins,
          onOpenRouting: windows !== undefined ? () => windows.openRouting() : showRouting,
          onOpenMedia: windows !== undefined ? () => windows.openMedia() : showMedia,
          onOpenProduction: windows !== undefined ? () => windows.openProduction() : showProduction,
          build: config.build,
        }),
        root,
      );
    const showRouting = (): void =>
      render(
        h(RoutingScreen, {
          client,
          store,
          engineLink,
          plugins,
          optimistic,
          toasts,
          onClose: showMixer,
        }),
        root,
      );
    const showProduction = (): void =>
      render(
        h(ProductionScreen, {
          client,
          video,
          engineLink,
          layerDrags,
          toasts,
          onClose: showMixer,
        }),
        root,
      );
    const showMedia = (): void =>
      render(h(MediaScreen, { client, store, engineLink, toasts, onClose: showMixer }), root);
    showMixer();
  }
  // 購読をつないでから全状態を要求し、スナップショットを取りこぼさないようにする。
  client.hello();
}

void main();
