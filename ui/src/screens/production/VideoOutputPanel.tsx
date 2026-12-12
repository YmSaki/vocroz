// SPDX-License-Identifier: AGPL-3.0-only
// 映像の外部出力（SRT 上の MPEG-TS）の設定と、開始と停止、接続テストを行う欄
// （docs/adr/0046-video-architecture.md）。Production Editor の右の列に、番組のプレビューの下に置く。
//
// 設定の入力中の値はこの欄だけが持つ下書きで、「設定を保存」でエンジンへ送る。表示する状態と結果は
// エンジンから届いた値だけを使う（エンジン主権）。passphrase はエンジンから返ってこないので、入力欄は
// 空から始め、送ったら消す。

import { useEffect, useRef, useState } from "preact/hooks";
import { t, type MessageKey } from "../../i18n/i18n";
import type { VideoOutput, VideoOutputConfig, VideoOutputKeyLength } from "../../ipc/messages";

/** 映像の外部出力の欄の props。 */
export interface VideoOutputPanelProps {
  output: VideoOutput;
  /** 外部出力のコマンドの ACK を待っているか。 */
  pending: boolean;
  onSaveConfig: (config: VideoOutputConfig) => void;
  onSetPassphrase: (passphrase: string) => void;
  onSetRunning: (running: boolean) => void;
  onTest: () => void;
}

const kKeyLengths: readonly VideoOutputKeyLength[] = ["AES_128", "AES_256"];

/** passphrase の長さ。エンジン（video の kMinStreamPassphraseBytes など）と同じ値。 */
const kMinPassphraseLength = 10;
const kMaxPassphraseLength = 79;

/**
 * 画面で passphrase の誤りを先に知らせるための確かめ。受け付けるかどうかを決めるのはエンジンで、
 * ここは入力中に直せるようにするだけ。
 */
function passphraseLooksValid(text: string): boolean {
  // eslint-disable-next-line no-control-regex
  const control = /[\u0000-\u001f\u007f]/;
  return (
    text.length >= kMinPassphraseLength &&
    text.length <= kMaxPassphraseLength &&
    !control.test(text)
  );
}

/** 下書きの数値欄。入力途中の文字列を残せるよう、数値に直すのは保存のときにする。 */
interface Draft {
  host: string;
  port: string;
  latency_ms: string;
  key_length: VideoOutputKeyLength;
  stream_id: string;
}

function draftOf(config: VideoOutputConfig): Draft {
  return { ...config, port: String(config.port), latency_ms: String(config.latency_ms) };
}

/** 下書きを設定に直す。数値として読めなければ null（範囲の検証はエンジンが行う）。 */
function configOf(draft: Draft): VideoOutputConfig | null {
  const port = Number(draft.port);
  const latency = Number(draft.latency_ms);
  if (draft.port.trim() === "" || draft.latency_ms.trim() === "") return null;
  if (!Number.isInteger(port) || !Number.isInteger(latency)) return null;
  return { ...draft, host: draft.host.trim(), port, latency_ms: latency };
}

function sameConfig(a: VideoOutputConfig, b: VideoOutputConfig): boolean {
  return (
    a.host === b.host &&
    a.port === b.port &&
    a.latency_ms === b.latency_ms &&
    a.key_length === b.key_length &&
    a.stream_id === b.stream_id
  );
}

/** 映像の外部出力の欄。 */
export function VideoOutputPanel({
  output,
  pending,
  onSaveConfig,
  onSetPassphrase,
  onSetRunning,
  onTest,
}: VideoOutputPanelProps) {
  const { config, state } = output;
  const [draft, setDraft] = useState<Draft>(() => draftOf(config));
  const [passphrase, setPassphrase] = useState("");
  const [showPassphrase, setShowPassphrase] = useState(false);
  // エンジンの設定の値が変わったら（保存の ACK のあとや、別の窓からの変更）、下書きを合わせる。
  // 状態の変化でも値の同じ config が別のオブジェクトとして届くので、参照ではなく値で比べる
  // （参照で比べると、保存していない宛先の変更が旧設定に戻ってしまう）。
  const appliedConfig = useRef(config);
  useEffect(() => {
    if (sameConfig(appliedConfig.current, config)) return;
    appliedConfig.current = config;
    setDraft(draftOf(config));
  }, [config]);

  const stopped = state === "STOPPED";
  const sending = state === "CONNECTING" || state === "RUNNING";
  const editable = stopped && !pending;
  const parsed = configOf(draft);
  const dirty = parsed === null || !sameConfig(parsed, config);
  // 保存していない変更があるときは始めない。画面の値と違う宛先へ送り出す誤りを防ぐため。
  const ready = config.host !== "" && output.passphrase_configured && !dirty;
  const passphraseError = passphrase !== "" && !passphraseLooksValid(passphrase);
  const update = (patch: Partial<Draft>) => setDraft((current) => ({ ...current, ...patch }));

  return (
    <section class="production-panel video-output-panel" aria-label={t("video_output.title")}>
      <h2>{t("video_output.title")}</h2>
      <p class="production-hint">{t("video_output.hint")}</p>
      <dl class="video-output-panel__status">
        <dt>{t("video_output.state")}</dt>
        <dd class={`video-output-state video-output-state--${state.toLowerCase()}`}>
          {t(`video_output.state.${state}` as MessageKey)}
        </dd>
        <dt>{t("video_output.result")}</dt>
        <dd>
          {output.last_result === null
            ? t("video_output.result.none")
            : t(`video_output.result.${output.last_result}` as MessageKey)}
        </dd>
      </dl>
      <div class="source-form__actions video-output-panel__actions">
        {sending ? (
          <button type="button" disabled={pending} onClick={() => onSetRunning(false)}>
            {t("video_output.stop")}
          </button>
        ) : (
          <button
            type="button"
            disabled={!stopped || !ready || pending}
            onClick={() => onSetRunning(true)}
          >
            {t("video_output.start")}
          </button>
        )}
        <button
          type="button"
          title={t("video_output.test_hint")}
          disabled={!stopped || !ready || pending}
          onClick={onTest}
        >
          {t("video_output.test")}
        </button>
      </div>
      <p class="production-hint">{t("video_output.result_note")}</p>

      <form
        class="video-output-panel__form"
        onSubmit={(event) => {
          event.preventDefault();
          if (parsed !== null) onSaveConfig(parsed);
        }}
      >
        <label class="production-field">
          <span>{t("video_output.host")}</span>
          <input
            type="text"
            value={draft.host}
            placeholder={t("video_output.host_placeholder")}
            disabled={!editable}
            spellcheck={false}
            onInput={(e) => update({ host: e.currentTarget.value })}
          />
        </label>
        <label class="production-field">
          <span>{t("video_output.port")}</span>
          <input
            type="number"
            min={1}
            max={65535}
            value={draft.port}
            disabled={!editable}
            onInput={(e) => update({ port: e.currentTarget.value })}
          />
        </label>
        <label class="production-field">
          <span>{t("video_output.latency")}</span>
          <input
            type="number"
            min={20}
            max={8000}
            value={draft.latency_ms}
            disabled={!editable}
            onInput={(e) => update({ latency_ms: e.currentTarget.value })}
          />
        </label>
        <label class="production-field">
          <span>{t("video_output.key_length")}</span>
          <select
            value={draft.key_length}
            disabled={!editable}
            onChange={(e) => update({ key_length: e.currentTarget.value as VideoOutputKeyLength })}
          >
            {kKeyLengths.map((length) => (
              <option key={length} value={length}>
                {t(`video_output.key_length.${length}` as MessageKey)}
              </option>
            ))}
          </select>
        </label>
        <label class="production-field">
          <span>{t("video_output.stream_id")}</span>
          <input
            type="text"
            value={draft.stream_id}
            disabled={!editable}
            spellcheck={false}
            onInput={(e) => update({ stream_id: e.currentTarget.value })}
          />
        </label>
        <div class="source-form__actions">
          <button type="submit" disabled={!editable || !dirty || parsed === null}>
            {t("video_output.save")}
          </button>
        </div>
      </form>

      <form
        class="video-output-panel__form"
        onSubmit={(event) => {
          event.preventDefault();
          if (!passphraseLooksValid(passphrase)) return;
          onSetPassphrase(passphrase);
          // 送った passphrase は画面に残さない。エンジンも passphrase を UI へ返さない。
          setPassphrase("");
          setShowPassphrase(false);
        }}
      >
        <label class="production-field">
          <span>{t("video_output.passphrase")}</span>
          <input
            type={showPassphrase ? "text" : "password"}
            value={passphrase}
            placeholder={t("video_output.passphrase_placeholder")}
            autocomplete="off"
            spellcheck={false}
            disabled={!editable}
            aria-invalid={passphraseError}
            onInput={(e) => setPassphrase(e.currentTarget.value)}
          />
        </label>
        <p class="production-hint">
          {passphraseError
            ? t("video_output.passphrase_invalid")
            : output.passphrase_configured
              ? t("video_output.passphrase_configured")
              : t("video_output.passphrase_missing")}
        </p>
        <div class="source-form__actions">
          <button
            type="button"
            disabled={passphrase === ""}
            onClick={() => setShowPassphrase((show) => !show)}
          >
            {showPassphrase ? t("video_output.passphrase_hide") : t("video_output.passphrase_show")}
          </button>
          <button type="submit" disabled={!editable || !passphraseLooksValid(passphrase)}>
            {t("video_output.passphrase_set")}
          </button>
        </div>
      </form>
    </section>
  );
}
