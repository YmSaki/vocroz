// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-host の起動オプションのパースの単体テスト。

#include "launch_options.h"

#include <array>
#include <variant>

#include <gtest/gtest.h>

namespace vocroz::plugin_host_app {
namespace {

template <std::size_t N>
std::variant<LaunchOptions, LaunchError> parse(const std::array<const char*, N>& args) {
    return parse_launch_options(common::Args{args.data(), args.size()});
}

TEST(LaunchOptionsTest, ParsesVersion) {
    const auto result = parse(std::array{"--version"});
    ASSERT_TRUE(std::holds_alternative<LaunchOptions>(result));
    EXPECT_EQ(std::get<LaunchOptions>(result).command, Command::kVersion);
}

TEST(LaunchOptionsTest, ParsesServe) {
    const auto result = parse(std::array{"--serve"});
    ASSERT_TRUE(std::holds_alternative<LaunchOptions>(result));
    EXPECT_EQ(std::get<LaunchOptions>(result).command, Command::kServe);
}

TEST(LaunchOptionsTest, RejectsNoArgumentsUnknownAndExtraArguments) {
    EXPECT_TRUE(std::holds_alternative<LaunchError>(
        parse_launch_options(common::Args{static_cast<const char* const*>(nullptr), 0})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(parse(std::array{"--scan"})));
    EXPECT_TRUE(std::holds_alternative<LaunchError>(parse(std::array{"--serve", "--version"})));
}

}  // namespace
}  // namespace vocroz::plugin_host_app
