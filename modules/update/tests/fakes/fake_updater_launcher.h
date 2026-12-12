// SPDX-License-Identifier: AGPL-3.0-only
//
// UpdaterLauncher のフェイク。起動の成否と確認の終了をテストが決め、起動の回数を記録する。
#pragma once

#include <optional>
#include <string>
#include <utility>

#include "vocroz/update/ports/updater_launcher.h"

namespace vocroz::update::fakes {

class FakeUpdaterLauncher final : public ports::UpdaterLauncher {
public:
    bool start_check() override {
        ++check_starts;
        running = can_start_check;
        return can_start_check;
    }

    std::optional<ports::UpdaterExit> poll_check() override {
        if (!running || !exit) {
            return std::nullopt;
        }
        running = false;
        return std::exchange(exit, std::nullopt);
    }

    bool start_apply() override {
        ++apply_starts;
        return can_start_apply;
    }

    /// 実行中の確認を、終了コードと標準出力で終わらせる。次の poll_check() が返す。
    void finish(int code, std::string output = {}) {
        exit = ports::UpdaterExit{code, std::move(output)};
    }

    bool can_start_check = true;
    bool can_start_apply = true;
    bool running = false;
    std::optional<ports::UpdaterExit> exit;
    int check_starts = 0;
    int apply_starts = 0;
};

}  // namespace vocroz::update::fakes
