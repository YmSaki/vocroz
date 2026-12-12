// SPDX-License-Identifier: AGPL-3.0-only
//
// PreviewSubscriptionGuard のテスト。映像の窓が閉じたら、エンジンが送った映像の全体の revision で
// プレビューの購読をやめるコマンドを 1 回だけ送り、メッセージはそのまま中継することを確かめる。

#include "preview_subscription_guard.h"

#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/json_codec.h"

#include "fakes/fake_message_channel.h"

namespace vocroz::pa_desktop {
namespace {

namespace cp = control_protocol;

class RecordingListener final : public cp::MessageListener {
public:
    void on_message(std::string_view message) override {
        messages.emplace_back(message);
    }
    void on_closed() override {
        ++closed;
    }
    std::vector<std::string> messages;
    int closed = 0;
};

std::string video_updated(cp::Revision revision) {
    cp::VideoUpdated event;
    event.video.entity_id = "video";
    event.video.revision = revision;
    return cp::encode_engine_to_ui(event);
}

// 送ったメッセージを、購読をやめるコマンドとして読む。違えば std::nullopt。
std::optional<cp::DiscreteCommand> as_release(const std::string& message) {
    const auto decoded = cp::decode_ui_to_engine(message);
    if (!decoded) {
        return std::nullopt;
    }
    const auto* command = std::get_if<cp::DiscreteCommand>(&decoded.value());
    if (command == nullptr) {
        return std::nullopt;
    }
    const auto* body = std::get_if<cp::SetVideoPreview>(&command->body);
    if (body == nullptr || body->enabled) {
        return std::nullopt;
    }
    return *command;
}

TEST(PreviewSubscriptionGuardTest, ReleasesWithLatestRevisionWhenWindowCloses) {
    cp::FakeMessageChannel engine;
    PreviewSubscriptionGuard guard(engine, "pvg-1", true);
    RecordingListener listener;
    guard.set_listener(&listener);

    engine.deliver(video_updated(3));
    engine.deliver(video_updated(5));
    // 窓が開いている間は何も送らない（購読は窓のページが行う）。
    EXPECT_TRUE(engine.sent().empty());

    guard.set_wanted(false);
    ASSERT_EQ(engine.sent().size(), 1U);
    const auto release = as_release(engine.sent()[0]);
    ASSERT_TRUE(release);
    EXPECT_EQ(release->entity_id, "video");
    EXPECT_EQ(release->expected_revision, 5U);
    EXPECT_EQ(release->request_id, "pvg-1.1");

    // 閉じた後に届いた知らせでは、もう一度は送らない。
    engine.deliver(video_updated(6));
    EXPECT_EQ(engine.sent().size(), 1U);
}

TEST(PreviewSubscriptionGuardTest, EachCloseSendsANewRequestId) {
    cp::FakeMessageChannel engine;
    PreviewSubscriptionGuard guard(engine, "pvg-1", true);
    RecordingListener listener;
    guard.set_listener(&listener);
    engine.deliver(video_updated(1));

    guard.set_wanted(false);
    guard.set_wanted(true);
    guard.set_wanted(false);
    ASSERT_EQ(engine.sent().size(), 2U);
    // エンジンは request_id を覚えて重複を捨てるので、閉じるたびに違う値にする。
    EXPECT_EQ(as_release(engine.sent()[0])->request_id, "pvg-1.1");
    EXPECT_EQ(as_release(engine.sent()[1])->request_id, "pvg-1.2");
}

TEST(PreviewSubscriptionGuardTest, WaitsForRevisionBeforeReleasing) {
    cp::FakeMessageChannel engine;
    PreviewSubscriptionGuard guard(engine, "pvg-1", true);
    RecordingListener listener;
    guard.set_listener(&listener);

    // revision がわからないうちは送れない（expected_revision が合わず拒否される）。
    guard.set_wanted(false);
    EXPECT_TRUE(engine.sent().empty());
    engine.deliver(video_updated(9));
    ASSERT_EQ(engine.sent().size(), 1U);
    EXPECT_EQ(as_release(engine.sent()[0])->expected_revision, 9U);
}

TEST(PreviewSubscriptionGuardTest, ReleasesOnceAfterAttachWhenWindowIsClosed) {
    cp::FakeMessageChannel engine;
    // 前の remote-pa が購読したまま終わったかもしれないので、窓がなければ最初に 1 回だけやめる。
    PreviewSubscriptionGuard guard(engine, "pvg-1", false);
    RecordingListener listener;
    guard.set_listener(&listener);

    engine.deliver(video_updated(2));
    ASSERT_EQ(engine.sent().size(), 1U);
    EXPECT_EQ(as_release(engine.sent()[0])->expected_revision, 2U);
    engine.deliver(video_updated(2));
    EXPECT_EQ(engine.sent().size(), 1U);
}

TEST(PreviewSubscriptionGuardTest, OpeningWindowCancelsPendingRelease) {
    cp::FakeMessageChannel engine;
    PreviewSubscriptionGuard guard(engine, "pvg-1", false);
    RecordingListener listener;
    guard.set_listener(&listener);

    // revision が届く前に窓が開いたら、窓のページが購読するのでやめない。
    guard.set_wanted(true);
    engine.deliver(video_updated(2));
    EXPECT_TRUE(engine.sent().empty());
}

TEST(PreviewSubscriptionGuardTest, RelaysEveryMessageUnchanged) {
    cp::FakeMessageChannel engine;
    PreviewSubscriptionGuard guard(engine, "pvg-1", true);
    RecordingListener listener;
    guard.set_listener(&listener);

    engine.deliver("not json");
    const auto video = video_updated(4);
    engine.deliver(video);
    ASSERT_EQ(listener.messages.size(), 2U);
    EXPECT_EQ(listener.messages[0], "not json");
    EXPECT_EQ(listener.messages[1], video);

    ASSERT_TRUE(guard.send("{\"type\":\"hello\"}"));
    ASSERT_EQ(engine.sent().size(), 1U);
    EXPECT_EQ(engine.sent()[0], "{\"type\":\"hello\"}");

    engine.close();
    EXPECT_EQ(listener.closed, 1);
}

}  // namespace
}  // namespace vocroz::pa_desktop
