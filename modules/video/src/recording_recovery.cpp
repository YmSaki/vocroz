// SPDX-License-Identifier: AGPL-3.0-only
//
// recording_recovery.h の実装。

#include "vocroz/video/recording_recovery.h"

#include "vocroz/video/fmp4_reader.h"

namespace vocroz::video {
namespace {

RecoveryOutcome decide(RecordingFile& file) {
    const auto size = file.size();
    if (!size) {
        return RecoveryOutcome::kFailed;
    }
    const auto layout = scan_fmp4(size.value(), [&file](std::uint64_t offset, auto out) {
        return file.read(offset, out).has_value();
    });
    if (!layout) {
        switch (layout.error()) {
            case Fmp4ReadError::kReadFailed:
                return RecoveryOutcome::kFailed;
            case Fmp4ReadError::kNoInitSegment:
            case Fmp4ReadError::kMalformed:
            case Fmp4ReadError::kTooLarge:
                return RecoveryOutcome::kUnreadable;
        }
        return RecoveryOutcome::kUnreadable;
    }
    if (layout.value().complete_bytes == size.value()) {
        return RecoveryOutcome::kComplete;
    }
    if (!file.truncate(layout.value().complete_bytes)) {
        return RecoveryOutcome::kFailed;
    }
    return RecoveryOutcome::kTruncated;
}

}  // namespace

RecoveryOutcome truncate_to_last_fragment(RecordingFile& file) {
    const auto outcome = decide(file);
    // 閉じられなくても、切り詰めはもう OS に渡してあるので結果は変えない。
    static_cast<void>(file.close());
    return outcome;
}

}  // namespace vocroz::video
