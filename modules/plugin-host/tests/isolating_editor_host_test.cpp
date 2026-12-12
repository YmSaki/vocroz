// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatingEditorHost の検証のうち、このプロセスに読み込んだインスタンスの振り分け。
// 別プロセスのホストに読み込んだインスタンスの振り分けは isolated_plugin_loader_test で確かめる。

#include <memory>

#include <gtest/gtest.h>

#include "vocroz/plugin_host/factories.h"

#include "fakes/fake_plugin_editor_host.h"
#include "fakes/fake_plugin_loader.h"
#include "fakes/fake_plugin_processor.h"

namespace vocroz::plugin_host {
namespace {

TEST(IsolatingEditorHostTest, ForwardsInProcessInstancesToTheInProcessHost) {
    auto in_process = std::make_unique<session::FakePluginEditorHost>();
    auto* fake = in_process.get();
    auto host = make_isolating_editor_host(std::move(in_process));
    session::FakePluginInstance instance(std::make_shared<audio_core::FakePluginProcessor>(),
                                         std::make_shared<int>(0));
    ASSERT_TRUE(host->open(instance, "x").has_value());
    EXPECT_TRUE(host->is_open(instance));
    EXPECT_EQ(fake->open_count(), 1U);
    host->close(instance);
    EXPECT_FALSE(host->is_open(instance));
    ASSERT_TRUE(host->open(instance, "x").has_value());
    host->close_all();
    EXPECT_EQ(fake->open_count(), 0U);
}

TEST(IsolatingEditorHostTest, RefusesInProcessInstancesWithoutAnInProcessHost) {
    auto host = make_isolating_editor_host(nullptr);
    session::FakePluginInstance instance(std::make_shared<audio_core::FakePluginProcessor>(),
                                         std::make_shared<int>(0));
    auto opened = host->open(instance, "x");
    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error(), session::PluginEditorError::kNotSupported);
    EXPECT_FALSE(host->is_open(instance));
    host->close(instance);
    host->close_all();
}

}  // namespace
}  // namespace vocroz::plugin_host
