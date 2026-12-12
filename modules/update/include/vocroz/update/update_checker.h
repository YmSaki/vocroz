// SPDX-License-Identifier: AGPL-3.0-only
//
// 更新の確認（pa-updater --check）の手順。マニフェストの取得と検証、パッケージのダウンロードと
// 検証までを行い、インストール先は変えない。セッションの稼働中に実行してよい。
#pragma once

#include "vocroz/update/manifest_verifier.h"
#include "vocroz/update/ports/staged_package.h"
#include "vocroz/update/ports/update_source.h"
#include "vocroz/update/ports/wall_clock.h"
#include "vocroz/update/semantic_version.h"

namespace vocroz::update {

/// 確認の結果。
enum class CheckOutcome {
    /// 現在の版が最新。
    kUpToDate,
    /// 新しい版をダウンロードし、検証した。--apply で適用できる。
    kUpdateStaged,
    /// マニフェストかパッケージの検証に失敗した。パッケージは破棄した。
    kRejected,
    /// 通信に失敗した。次回の確認で再び試す。
    kUnavailable,
    /// 署名は正しいが、マニフェストの有効期限が過ぎている。更新の有無を確認できなかったものとして
    /// 扱い、次回の確認で再び試す。「最新」と扱わないのは、過去の正規のマニフェストを配り続けて
    /// 更新を止める攻撃（freeze）を、利用者に「最新」と見せないため。
    kExpired,
};

/// 更新を確認する。
class UpdateChecker {
public:
    /// @param verifier 埋め込みの公開鍵を持つマニフェストの検証器
    /// @param running_version 現在動いているバージョン
    /// @param source 取得先。参照先は UpdateChecker より長く生きること
    /// @param package ステージング領域のパッケージ。参照先は UpdateChecker より長く生きること
    /// @param clock 有効期限の判定に使う壁時計。参照先は UpdateChecker より長く生きること
    UpdateChecker(ManifestVerifier verifier, SemanticVersion running_version,
                  ports::UpdateSource& source, ports::StagedPackage& package,
                  const ports::WallClock& clock);

    /// 更新を確認し、新しい版があればダウンロードして検証する。
    /// @return 確認の結果。コントロールスレッドから呼ぶ（ブロッキング I/O を含む）。
    [[nodiscard]] CheckOutcome check();

private:
    ManifestVerifier verifier_;
    SemanticVersion running_version_;
    ports::UpdateSource& source_;
    ports::StagedPackage& package_;
    const ports::WallClock& clock_;
};

}  // namespace vocroz::update
