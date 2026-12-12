// SPDX-License-Identifier: AGPL-3.0-only
//
// video-io の中だけで使う定数。
#pragma once

#include <cstdint>

namespace vocroz::video_io {

/// 録画の書き出しを止める空き容量の下限（64 MiB）。音声の録音（modules/media の
/// kMinFreeDiskBytes、docs/adr/0043-recording-and-media-player.md）と同じ値にする
/// （docs/adr/0046-video-architecture.md）。空きを使い切ると、索引の書き込みと閉じる処理まで
/// 失敗するうえ、OS とほかのアプリの動作に要る空きもなくなるため。
inline constexpr std::uint64_t kMinRecordingFreeDiskBytes = 64ULL * 1024 * 1024;

}  // namespace vocroz::video_io
