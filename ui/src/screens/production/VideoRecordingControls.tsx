// SPDX-License-Identifier: AGPL-3.0-only
// 番組の録画。録音とは別の entity を使い、親機から届いた状態だけを表示する。
import { t } from "../../i18n/i18n";
import type { VideoRecorder } from "../../ipc/messages";

interface VideoRecordingControlsProps {
  recorder: VideoRecorder;
  pending: boolean;
  onSetRecording: (recording: boolean) => void;
}

export function VideoRecordingControls({
  recorder,
  pending,
  onSetRecording,
}: VideoRecordingControlsProps) {
  const recording = recorder.state === "RECORDING";
  return (
    <div class="production-recording">
      <button type="button" disabled={pending} onClick={() => onSetRecording(!recording)}>
        {t(recording ? "production.record_stop" : "production.record_start")}
      </button>
      <span role="status" aria-label={t("feature.video_recording")}>
        {t(`production.record_state.${recorder.state}`)}
        {recorder.take !== null && ` · ${recorder.take}`}
        {recorder.last_result !== null && (
          <span> · {t(`production.record_result.${recorder.last_result}`)}</span>
        )}
      </span>
    </div>
  );
}
