// SPDX-License-Identifier: AGPL-3.0-only
//
// make_instance_scope_name() の実装。

#include "instance_scope.h"

#include "vocroz/ipc/pipe_name.h"

namespace vocroz::pa_desktop {
namespace {

std::string_view mode_part(Mode mode) noexcept {
    switch (mode) {
        case Mode::kHost:
            return "host";
        case Mode::kClient:
            return "client";
    }
    return "host";
}

}  // namespace

std::string make_instance_scope_name(std::string_view user_sid, std::string_view data_dir_utf8,
                                     Mode mode) {
    std::string name{"vocroz-remote-pa-"};
    name.append(mode_part(mode));
    name.push_back('-');
    name.append(user_sid);
    name.push_back('-');
    name.append(ipc::make_data_dir_key(data_dir_utf8));
    return name;
}

}  // namespace vocroz::pa_desktop
