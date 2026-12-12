// SPDX-License-Identifier: AGPL-3.0-only
// 起動時にネイティブ側から受け取る設定（モード、表示言語、招待）を読む。
//
// JUCE 上では WebBrowserComponent の初期化データ（window.__JUCE__.initialisationData）で受け取る。
// 親機モードでは、ミキサー、ルーティング、メディア、映像（Production Editor）の窓を別の WebView で
// 開くので、どの画面かと、コマンドの request_id の接頭辞も受け取る（docs/adr/0038-routing-window.md、
// docs/adr/0043-recording-and-media-player.md、docs/adr/0046-video-architecture.md）。
// remote-pa は起動引数（--mode、--lang、--join）を検証してからここに渡す（docs/adr/0007-launch-interface.md）。
// ブラウザでの開発時は、同じ名前の URL のクエリ（?mode=client&lang=en&join=...）で指定する。
// 「このアプリについて」に出すバージョンとソースの入手先も、ネイティブ側がビルド時の値を渡す
// （docs/adr/0062-third-party-notices-and-release.md）。

/** 画面のモード。起動ごとに固定し、起動中には切り替えない。 */
export type UiMode = "host" | "client";

/** 窓に表示する画面。 */
export type UiScreen = "main" | "routing" | "media" | "production";

/** 実行ファイルのビルド時の情報。ブラウザでの開発時はどれも undefined。 */
export interface BuildInfo {
  /** 製品のバージョン。 */
  version: string | undefined;
  /** AGPL の対応するソースの入手先の URL。 */
  sourceUrl: string | undefined;
  /** 実行ファイルを作ったソースのリビジョン。手元のビルドでは undefined。 */
  sourceRevision: string | undefined;
}

/** ビルド時の情報が分からないとき（ブラウザでの開発時やテスト）の値。 */
export const kUnknownBuild: BuildInfo = {
  version: undefined,
  sourceUrl: undefined,
  sourceRevision: undefined,
};

/** 起動時の設定。 */
export interface LaunchConfig {
  mode: UiMode;
  /** 表示言語の指定。なければ OS の表示言語に合わせる。 */
  lang: string | undefined;
  /** 子機モードで最初に入力欄に入れておく招待。 */
  invite: string | undefined;
  /** 表示する画面。指定がなければモードの主画面。 */
  screen: UiScreen;
  /** コマンドの request_id の接頭辞。同じエンジンにつながる窓ごとに違う値をネイティブ側が渡す。 */
  requestPrefix: string | undefined;
  /** 「このアプリについて」に出すビルド時の情報。 */
  build: BuildInfo;
}

/**
 * 初期化データの値を文字列として読む。JUCE は値を配列で渡すことがあるので、先頭の要素を使う。
 * @param value 初期化データの値
 */
function readString(value: unknown): string | undefined {
  const first = Array.isArray(value) ? (value as unknown[])[0] : value;
  return typeof first === "string" && first !== "" ? first : undefined;
}

/** 画面の指定を読む。知らない値は主画面にする。 */
function screenOf(value: string | undefined): UiScreen {
  return value === "routing" || value === "media" || value === "production" ? value : "main";
}

/**
 * 起動時の設定を読む。初期化データを URL のクエリより優先する。
 * @param initialisationData JUCE の初期化データ。JUCE 上でなければ undefined
 * @param search URL のクエリ文字列（location.search）
 * @returns 起動時の設定。モードの指定が不正なら親機モード、画面の指定が不正なら主画面
 */
export function readLaunchConfig(
  initialisationData: Record<string, unknown> | undefined,
  search: string,
): LaunchConfig {
  const query = new URLSearchParams(search);
  const pick = (name: string) =>
    readString(initialisationData?.[name]) ?? readString(query.get(name));
  return {
    mode: pick("mode") === "client" ? "client" : "host",
    lang: pick("lang"),
    invite: pick("join"),
    screen: screenOf(pick("screen")),
    requestPrefix: pick("request_prefix"),
    build: {
      version: pick("version"),
      sourceUrl: pick("source_url"),
      sourceRevision: pick("source_revision"),
    },
  };
}
