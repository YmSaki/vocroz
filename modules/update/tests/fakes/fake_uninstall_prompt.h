// SPDX-License-Identifier: AGPL-3.0-only
//
// UninstallPrompt のフェイク。テストが答えを決め、尋ねられた回数を記録する。
#pragma once

#include "vocroz/update/ports/uninstall_prompt.h"

namespace vocroz::update::fakes {

class FakeUninstallPrompt final : public ports::UninstallPrompt {
public:
    bool confirm_ending_session() override {
        ++asked;
        return answer;
    }

    bool answer = false;
    int asked = 0;
};

}  // namespace vocroz::update::fakes
