// SPDX-License-Identifier: AGPL-3.0-only
//
// 単一インスタンスの範囲の名前の導出（make_instance_scope_name）のテスト。

#include "instance_scope.h"

#include <string>

#include <gtest/gtest.h>

#include "vocroz/ipc/pipe_name.h"

namespace vocroz::pa_desktop {
namespace {

constexpr std::string_view kSid = "S-1-5-21-1111111111-2222222222-3333333333-1001";
constexpr std::string_view kDir = R"(C:\Users\a\AppData\Local\VOCROZ)";

TEST(InstanceScopeTest, NamesModeUserAndDataDir) {
    EXPECT_EQ(make_instance_scope_name(kSid, kDir, Mode::kClient),
              "vocroz-remote-pa-client-" + std::string{kSid} + "-" + ipc::make_data_dir_key(kDir));
    EXPECT_EQ(make_instance_scope_name(kSid, kDir, Mode::kHost),
              "vocroz-remote-pa-host-" + std::string{kSid} + "-" + ipc::make_data_dir_key(kDir));
}

TEST(InstanceScopeTest, HostAndClientAreSeparateScopes) {
    // 親機モードと子機モードは同じ PC で同時に起動できる。
    EXPECT_NE(make_instance_scope_name(kSid, kDir, Mode::kHost),
              make_instance_scope_name(kSid, kDir, Mode::kClient));
}

TEST(InstanceScopeTest, DiffersByUserAndDataDir) {
    const std::string base = make_instance_scope_name(kSid, kDir, Mode::kClient);
    EXPECT_NE(make_instance_scope_name("S-1-5-21-9", kDir, Mode::kClient), base);
    EXPECT_NE(make_instance_scope_name(kSid, R"(C:\data\client2)", Mode::kClient), base);
}

TEST(InstanceScopeTest, SameFolderWrittenDifferentlyIsTheSameScope) {
    const std::string base = make_instance_scope_name(kSid, kDir, Mode::kClient);
    EXPECT_EQ(make_instance_scope_name(kSid, "c:/users/A/appdata/local/vocroz/", Mode::kClient),
              base);
}

TEST(InstanceScopeTest, HasNoBackslash) {
    // ミューテックスの名前空間 Local\ の後ろに付けるので、\ を含めない。
    EXPECT_EQ(make_instance_scope_name(kSid, kDir, Mode::kHost).find('\\'), std::string::npos);
}

}  // namespace
}  // namespace vocroz::pa_desktop
