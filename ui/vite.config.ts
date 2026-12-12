// SPDX-License-Identifier: AGPL-3.0-only
// UI のビルドとテストの設定。
// JSX は Vite に組み込みの Oxc で Preact に変換し、Babel のプラグインに依存しない（依存を最小限にするため）。
// 成果物（dist/）は remote-pa にバイナリリソースとして埋め込み、JUCE のリソースプロバイダーで配信する。
/// <reference types="vitest/config" />
import { defineConfig, type Plugin } from "vite";

/**
 * 製品の UI に適用する Content-Security-Policy。
 * WebView の中のスクリプトはネイティブ連携（window.__JUCE__）でエンジンへのコマンドをすべて送れるので、
 * 子機の表示名などからスクリプトを差し込まれても実行させない（多層防御。docs/security/threat-model.md）。
 * - スクリプト、スタイル、そのほかの読み込みはリソースプロバイダーのルート（'self'）だけ。
 *   インラインのスクリプトとスタイル、eval は許さない。Vite の成果物は外部ファイルの読み込みだけで動く。
 *   Preact の style={{...}} は CSSOM で書き込むので、style-src の対象にならない。
 * - JUCE がページに足す連携のスクリプトと、ネイティブ側からのイベントの送り込みは WebView2 の
 *   AddScriptToExecuteOnDocumentCreated と ExecuteScript で実行され、ページの CSP を受けない。
 * - frame-ancestors は meta では効かないので書かない（ほかのページに埋め込まれる経路がない）。
 */
const kContentSecurityPolicy = [
  "default-src 'self'",
  "script-src 'self'",
  "style-src 'self'",
  "img-src 'self'",
  "font-src 'self'",
  "connect-src 'self'",
  "object-src 'none'",
  "base-uri 'none'",
  "form-action 'none'",
].join("; ");

/**
 * ビルドの成果物の index.html にだけ CSP を入れる。開発サーバーは HMR のためにスタイルを
 * インラインで差し込むので、ui/index.html に直接書くと npm run dev の画面が崩れる。
 */
function contentSecurityPolicy(): Plugin {
  return {
    name: "vocroz-content-security-policy",
    apply: "build",
    transformIndexHtml: () => [
      {
        tag: "meta",
        attrs: { "http-equiv": "Content-Security-Policy", content: kContentSecurityPolicy },
        injectTo: "head-prepend",
      },
    ],
  };
}

export default defineConfig({
  plugins: [contentSecurityPolicy()],
  // リソースプロバイダーはルートからの相対パスで配信するので、絶対パスを埋め込まない。
  base: "./",
  // 「このアプリについて」は、リポジトリの licenses/ にある第三者のライセンス文を取り込んで表示する
  // （docs/adr/0062-third-party-notices-and-release.md）。開発サーバーとテストは ui/ の外を既定で
  // 読ませないので、licenses/ だけを足す。
  server: {
    fs: {
      allow: [".", "../licenses"],
    },
  },
  // Vite 8 は変換を esbuild から Oxc に替え、esbuild の設定は非推奨になった。Vitest は Oxc の設定を
  // 自分でも足すので、esbuild のままだとテストでは JSX の設定が無視される（tsconfig.json の値で動いていた）。
  oxc: {
    jsx: {
      runtime: "automatic",
      importSource: "preact",
    },
  },
  build: {
    outDir: "dist",
    emptyOutDir: true,
    // WebView2 は Chromium ベースなので、新しい構文をそのまま出力してよい。
    target: "es2022",
  },
  test: {
    environment: "jsdom",
    setupFiles: ["./src/test-setup.ts"],
    include: ["src/**/*.test.{ts,tsx}"],
  },
});
