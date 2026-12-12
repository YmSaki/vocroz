// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa から見た更新の確認と適用の判断（docs/adr/0013-installer-and-updater.md）。
// いつ pa-updater --check を起動するか（起動時と 24 時間ごと、手動）、終了コードの解釈、
// 「更新して再起動」を受け付けてよいか（本番中のブロック）をここに集める。
// pa-updater の起動は UpdaterLauncher ポート経由で行い、OS の API は呼ばない。
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/result.h"
#include "vocroz/update/ports/updater_launcher.h"
#include "vocroz/update/semantic_version.h"

namespace vocroz::update {

/// 確認と適用の進み具合。
enum class UpdatePhase {
    kIdle,      ///< 確認も適用もしていない
    kChecking,  ///< pa-updater --check の終了を待っている
    kApplying,  ///< pa-updater --apply --restart を起動した（この後アプリは終わる）
};

/// 確認の結果。
enum class CheckResult {
    kUpToDate,   ///< 今の版が最新（終了コード 0）
    kAvailable,  ///< 新しい版をダウンロードして検証した（終了コード 10）
    kRejected,  ///< 検証に失敗し、ダウンロードしたものを捨てた（終了コード 21）
    kFailed,  ///< 起動できない、通信の失敗、そのほかの終了コード
};

/// 確認か適用の要求を受け付けなかった理由。
enum class UpdateRequestError {
    kBusy,           ///< 確認中か適用中
    kNoUpdate,       ///< 適用できる更新がない
    kSessionActive,  ///< セッションの稼働中（本番中は適用しない）
    kLaunchFailed,   ///< pa-updater を起動できなかった
};

/// 確認と適用の状態。
struct UpdateStatus {
    UpdatePhase phase = UpdatePhase::kIdle;
    /// 適用できる新しい版。なければ std::nullopt。
    std::optional<SemanticVersion> available;
    /// 直前の確認の結果。まだ確認していなければ std::nullopt。
    std::optional<CheckResult> last_check;
    /// 状態が変わるたびに進む版。UI の revision に使う。
    std::uint64_t revision = 0;

    friend bool operator==(const UpdateStatus&, const UpdateStatus&) = default;
};

/// 終わった確認の報告。UI への通知の判断に使う。
struct CheckReport {
    CheckResult result = CheckResult::kFailed;
    /// 利用者が「更新を確認」で始めた確認か（自動の確認の失敗は知らせないため）。
    bool requested_by_user = false;
    /// これまで知らなかった版が見つかった（同じ版を 24 時間ごとに知らせ直さないため）。
    bool newly_available = false;

    friend bool operator==(const CheckReport&, const CheckReport&) = default;
};

/// 自動の確認の間隔。起動時に 1 回確認し、以降はこの間隔で確認する。
inline constexpr std::chrono::hours kAutomaticCheckInterval{24};

/// 更新の確認と適用の判断。
/// スレッド安全性: すべて同じスレッド（remote-pa の JUCE のメッセージスレッド）から呼ぶ。
class UpdateMonitor {
public:
    /// @param launcher pa-updater の起動。このオブジェクトより長く生存させる
    /// @param clock 時刻。このオブジェクトより長く生存させる
    /// @param automatic_checks 起動時と 24 時間ごとに自動で確認するか（--no-update-check で
    ///        false）。false でも手動の確認と適用はできる
    UpdateMonitor(ports::UpdaterLauncher& launcher, const common::Clock& clock,
                  bool automatic_checks);

    /// 定期的に呼ぶ（1 秒ほどの間隔）。終わった確認を取り込み、自動の確認の時刻なら始める。
    /// @return この呼び出しで確認が終わったなら、その報告
    [[nodiscard]] std::optional<CheckReport> poll();

    /// 利用者の操作で今すぐ確認を始める。次の自動の確認はここから 24 時間後にする。
    /// @return 始めたら成功。確認中か適用中なら kBusy。起動できなければ成功とし、結果を
    ///         kFailed にする（確認の失敗として知らせるため）
    [[nodiscard]] common::Result<void, UpdateRequestError> request_check();

    /// 確認済みの更新の適用（pa-updater --apply --restart の起動）を求める。
    /// @param session_active セッションの稼働中か。判定できないときは true を渡す（フェイルセーフ）
    /// @return 起動したら成功（呼び出し側はアプリを終える）。確認中か適用中なら kBusy、
    ///         更新がなければ kNoUpdate、稼働中なら kSessionActive、起動できなければ kLaunchFailed
    [[nodiscard]] common::Result<void, UpdateRequestError> request_apply(bool session_active);

    /// 今の状態。
    [[nodiscard]] const UpdateStatus& status() const noexcept {
        return status_;
    }

private:
    void start_check(bool requested_by_user);
    [[nodiscard]] CheckReport finish_check(const ports::UpdaterExit& exit);
    void bump() noexcept;

    ports::UpdaterLauncher& launcher_;
    const common::Clock& clock_;
    bool automatic_checks_;
    UpdateStatus status_;
    // 次の自動の確認の時刻。起動時の確認のため、最初は作った時刻にする。
    common::Clock::TimePoint next_check_;
    // 実行中の確認を利用者が始めたか。
    bool check_requested_by_user_ = false;
    // 起動できなかった確認の報告。次の poll() で返し、終わった確認と同じ経路で知らせる。
    std::optional<CheckReport> pending_report_;
};

}  // namespace vocroz::update
