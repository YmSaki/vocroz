// SPDX-License-Identifier: AGPL-3.0-only
//
// launch_options.h の実装。

#include "launch_options.h"

#include <string_view>

namespace vocroz::plugin_host_app {

std::variant<LaunchOptions, LaunchError> parse_launch_options(common::Args args) {
    if (args.size() == 1 && std::string_view{args[0]} == "--version") {
        return LaunchOptions{Command::kVersion};
    }
    if (args.size() == 1 && std::string_view{args[0]} == "--serve") {
        return LaunchOptions{Command::kServe};
    }
    return LaunchError{"--version か --serve のどちらかだけを指定します"};
}

}  // namespace vocroz::plugin_host_app
