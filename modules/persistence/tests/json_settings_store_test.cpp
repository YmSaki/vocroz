// SPDX-License-Identifier: AGPL-3.0-only
//
// JsonSettingsStore のテスト。保存の途中で止まった状態や壊れたファイルを実際のファイルで再現し、
// バックアップか既定値で読み込めること、それを使って起動したセッションが全ミュートで始まることを確かめる。

#include "json_settings_store.h"

#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/session/client_session.h"
#include "vocroz/session/host_session.h"

#include "fakes/fake_capture_control.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_external_output_control.h"
#include "fakes/fake_host_link.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_media_library.h"
#include "fakes/fake_media_player_control.h"
#include "fakes/fake_midi_input_control.h"
#include "fakes/fake_midi_send_control.h"
#include "fakes/fake_mixer_control.h"
#include "fakes/fake_output_device_control.h"
#include "fakes/fake_peer_link.h"
#include "fakes/fake_playout_control.h"
#include "fakes/fake_plugin_rack.h"
#include "fakes/fake_plugin_scan_control.h"
#include "fakes/fake_recorder_control.h"
#include "fakes/fake_rendezvous_client.h"
#include "fakes/fake_secret_store.h"
#include "fakes/fake_secure_random.h"
#include "fakes/fake_ui_event_sink.h"
#include "fakes/fake_video_process_control.h"
#include "persistence_constants.h"
#include "settings_codec.h"
#include "support/temp_directory.h"

namespace vocroz::persistence {
namespace {

using session::SettingsError;

session::HostSettings host_settings(double gain_db) {
    session::HostSettings s;
    s.session_name = "合奏";
    s.output_device_id = "speaker-1";
    s.master_gain_db = gain_db;
    return s;
}

class JsonSettingsStoreTest : public ::testing::Test {
protected:
    std::filesystem::path host_path() const {
        return dir_.path() / "host-settings.json";
    }

    std::filesystem::path client_path() const {
        return dir_.path() / "client-settings.json";
    }

    bool logged(common::LogLevel level) const {
        for (const auto& entry : logger_.entries()) {
            if (entry.level == level) {
                return true;
            }
        }
        return false;
    }

    TempDirectory dir_;
    common::FakeLogger logger_;
    JsonSettingsStore store_{dir_.path(), logger_};
};

TEST_F(JsonSettingsStoreTest, ReportsNotFoundOnFirstLaunch) {
    const auto host = store_.load_host();
    ASSERT_FALSE(host);
    EXPECT_EQ(host.error(), SettingsError::kNotFound);
    const auto client = store_.load_client();
    ASSERT_FALSE(client);
    EXPECT_EQ(client.error(), SettingsError::kNotFound);
}

TEST_F(JsonSettingsStoreTest, LoadsWhatWasSaved) {
    ASSERT_TRUE(store_.save_host(host_settings(-3.0)));
    session::ClientSettings client;
    client.display_name = "Gt.";
    client.send_level_db = -12.0;
    ASSERT_TRUE(store_.save_client(client));

    JsonSettingsStore reopened{dir_.path(), logger_};
    ASSERT_TRUE(reopened.load_host());
    EXPECT_EQ(reopened.load_host().value(), host_settings(-3.0));
    ASSERT_TRUE(reopened.load_client());
    EXPECT_EQ(reopened.load_client().value(), client);
}

TEST_F(JsonSettingsStoreTest, HostAndClientUseSeparateFiles) {
    ASSERT_TRUE(store_.save_host(host_settings(0.0)));
    EXPECT_TRUE(std::filesystem::exists(host_path()));
    EXPECT_FALSE(std::filesystem::exists(client_path()));
}

TEST_F(JsonSettingsStoreTest, SavesPluginStatesInTheirOwnFile) {
    const std::vector<session::SavedPluginState> states{{"fx-1", "VST3-EQ", {1, 2, 3}}};
    ASSERT_TRUE(store_.save_host(host_settings(0.0)));
    ASSERT_TRUE(store_.save_plugin_states(states));
    EXPECT_TRUE(std::filesystem::exists(dir_.path() / "plugin-states.json"));

    JsonSettingsStore reopened{dir_.path(), logger_};
    const auto loaded = reopened.load_plugin_states();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), states);
    // 設定のファイルには状態を入れない。
    EXPECT_EQ(reopened.load_host().value(), host_settings(0.0));
}

TEST_F(JsonSettingsStoreTest, ReadsPluginStateFilesLargerThanTheSettingsLimit) {
    // 設定のファイルの上限（1 MiB）を超えても、状態のファイルは読める。
    const std::vector<session::SavedPluginState> states{
        {"fx-1", "VST3-EQ", std::vector<std::uint8_t>(session::kMaxPluginStateBytes, 0x5A)}};
    ASSERT_TRUE(store_.save_plugin_states(states));
    const auto loaded = store_.load_plugin_states();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), states);
}

TEST_F(JsonSettingsStoreTest, RestoresFromBackupWhenMainFileIsCorrupted) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    write_text(host_path(), "{\"schema_version\":1,\"session_na");

    const auto loaded = store_.load_host();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), host_settings(-1.0));
    EXPECT_TRUE(logged(common::LogLevel::kWarning));
}

TEST_F(JsonSettingsStoreTest, RestoresFromBackupWhenInterruptedBeforeFinalRename) {
    // 保存の 2 段目（本体をバックアップへ移す）の直後で止まった状態: 本体がなく、
    // バックアップに前回の内容、一時ファイルに今回の内容がある。
    write_text(dir_.path() / "host-settings.json.bak", encode_host_settings(host_settings(-4.0)));
    write_text(dir_.path() / "host-settings.json.tmp", encode_host_settings(host_settings(-5.0)));

    const auto loaded = store_.load_host();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), host_settings(-4.0));
}

TEST_F(JsonSettingsStoreTest, IgnoresHalfWrittenTemporaryFile) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    write_text(dir_.path() / "host-settings.json.tmp", "{\"schema_ver");

    const auto loaded = store_.load_host();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), host_settings(-1.0));
}

TEST_F(JsonSettingsStoreTest, ReportsCorruptedWhenMainAndBackupAreBroken) {
    write_text(host_path(), "not json");
    write_text(dir_.path() / "host-settings.json.bak", "");

    const auto loaded = store_.load_host();
    ASSERT_FALSE(loaded);
    EXPECT_EQ(loaded.error(), SettingsError::kCorrupted);
    EXPECT_TRUE(logged(common::LogLevel::kError));
}

TEST_F(JsonSettingsStoreTest, SavingOverCorruptedFileKeepsGoodBackup) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    write_text(host_path(), "broken");

    ASSERT_TRUE(store_.save_host(host_settings(-3.0)));
    EXPECT_EQ(store_.load_host().value(), host_settings(-3.0));
    EXPECT_EQ(decode_host_settings(read_text(dir_.path() / "host-settings.json.bak")),
              host_settings(-1.0));
}

// --- 新しい版が書いたファイル（ロールバックした旧版が読む） ---

// 今の版より 1 つ新しい形式のバージョンの設定。中身はこの版でも読める形にしておき、
// バージョンだけを理由に読まないことを確かめる。
std::string newer_host_file(double gain_db) {
    std::string text = encode_host_settings(host_settings(gain_db));
    const std::string from = "\"schema_version\": " + std::to_string(kSettingsSchemaVersion);
    const std::string to = "\"schema_version\": " + std::to_string(kSettingsSchemaVersion + 1);
    text.replace(text.find(from), from.size(), to);
    return text;
}

TEST_F(JsonSettingsStoreTest, RestoresFromBackupWhenMainFileIsFromANewerVersion) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    write_text(host_path(), newer_host_file(-7.0));

    const auto loaded = store_.load_host();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), host_settings(-1.0));
    EXPECT_TRUE(logged(common::LogLevel::kWarning));
}

TEST_F(JsonSettingsStoreTest, UsesDefaultsWhenMainAndBackupAreFromANewerVersion) {
    write_text(host_path(), newer_host_file(-7.0));
    write_text(dir_.path() / "host-settings.json.bak", newer_host_file(-8.0));

    const auto loaded = store_.load_host();
    ASSERT_FALSE(loaded);
    EXPECT_EQ(loaded.error(), SettingsError::kCorrupted);
}

TEST_F(JsonSettingsStoreTest, SavingOverNewerVersionMovesItAsideAndKeepsGoodBackup) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    const auto newer = newer_host_file(-7.0);
    write_text(host_path(), newer);

    ASSERT_TRUE(store_.save_host(host_settings(-3.0)));
    EXPECT_EQ(store_.load_host().value(), host_settings(-3.0));
    // 新しい版のファイルは消さずに退避し、壊れたファイルと同じくバックアップには回さない。
    EXPECT_EQ(read_text(dir_.path() / "host-settings.json.newer"), newer);
    EXPECT_EQ(decode_host_settings(read_text(dir_.path() / "host-settings.json.bak")),
              host_settings(-1.0));
}

TEST_F(JsonSettingsStoreTest, DoesNotMoveCorruptedOrCurrentFilesAside) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    write_text(host_path(), "broken");
    ASSERT_TRUE(store_.save_host(host_settings(-3.0)));
    EXPECT_FALSE(std::filesystem::exists(dir_.path() / "host-settings.json.newer"));
}

TEST_F(JsonSettingsStoreTest, SavingClientOverNewerVersionMovesItAside) {
    session::ClientSettings client;
    client.display_name = "Gt.";
    std::string newer = encode_client_settings(client);
    const std::string from = "\"schema_version\": " + std::to_string(kSettingsSchemaVersion);
    newer.replace(newer.find(from), from.size(),
                  "\"schema_version\": " + std::to_string(kSettingsSchemaVersion + 1));
    write_text(client_path(), newer);

    ASSERT_FALSE(store_.load_client());
    ASSERT_TRUE(store_.save_client(client));
    EXPECT_EQ(read_text(dir_.path() / "client-settings.json.newer"), newer);
    EXPECT_EQ(store_.load_client().value(), client);
}

// --- 起動の初期ミュート ---

class SettingsCorruptionStartupTest : public JsonSettingsStoreTest {
protected:
    common::FakeClock clock_;
    session::FakeUiEventSink ui_;
};

TEST_F(SettingsCorruptionStartupTest, HostStartsWithMasterMutedFromBackup) {
    ASSERT_TRUE(store_.save_host(host_settings(-1.0)));
    ASSERT_TRUE(store_.save_host(host_settings(-2.0)));
    write_text(host_path(), std::string("\x00\x01garbage", 9));

    session::FakeMixerControl mixer;
    session::FakeOutputDeviceControl outputs;
    session::FakePeerLink peers;
    session::FakeRendezvousClient rendezvous;
    session::FakeSecureRandom random;
    session::FakePlayoutControl playout;
    session::FakeExternalOutputControl external_output;
    session::FakeRecorderControl recorder;
    session::FakeMediaPlayerControl media_player;
    session::FakeMediaLibrary media_library;
    session::FakeSecretStore secrets;
    session::FakePluginRack plugins;
    session::FakePluginScanControl plugin_scan;
    session::FakeVideoProcessControl video_process;
    session::FakeMidiInputControl midi_inputs;
    session::HostSession host{{},
                              {ui_, mixer, outputs, peers, rendezvous, store_, random, clock_,
                               logger_, playout, external_output, secrets, plugins, plugin_scan,
                               recorder, media_player, media_library, video_process, midi_inputs}};
    host.start();

    EXPECT_TRUE(mixer.master_muted());
    EXPECT_EQ(mixer.master_gain_db(), control_protocol::GainDb{-1.0});
}

TEST_F(SettingsCorruptionStartupTest, HostStartsWithMasterMutedAndDefaultsWhenNothingIsReadable) {
    write_text(host_path(), "garbage");
    write_text(dir_.path() / "host-settings.json.bak", "garbage");

    session::FakeMixerControl mixer;
    session::FakeOutputDeviceControl outputs;
    session::FakePeerLink peers;
    session::FakeRendezvousClient rendezvous;
    session::FakeSecureRandom random;
    session::FakePlayoutControl playout;
    session::FakeExternalOutputControl external_output;
    session::FakeRecorderControl recorder;
    session::FakeMediaPlayerControl media_player;
    session::FakeMediaLibrary media_library;
    session::FakeSecretStore secrets;
    session::FakePluginRack plugins;
    session::FakePluginScanControl plugin_scan;
    session::FakeVideoProcessControl video_process;
    session::FakeMidiInputControl midi_inputs;
    session::HostSession host{{},
                              {ui_, mixer, outputs, peers, rendezvous, store_, random, clock_,
                               logger_, playout, external_output, secrets, plugins, plugin_scan,
                               recorder, media_player, media_library, video_process, midi_inputs}};
    host.start();

    EXPECT_TRUE(mixer.master_muted());
    EXPECT_EQ(mixer.master_gain_db(), session::HostSettings{}.master_gain_db);
}

TEST_F(SettingsCorruptionStartupTest, ClientStartsWithSendMutedWhenSettingsAreCorrupted) {
    write_text(client_path(), "{\"schema_version\":1,\"display_name\":\"Vo\",\"sel");

    session::FakeCaptureControl capture;
    session::FakeHostLink link;
    session::FakeRendezvousClient rendezvous;
    session::FakeOutputDeviceControl client_outputs;
    session::FakeMidiSendControl midi;
    session::ClientSession client{
        {ui_, capture, link, client_outputs, midi, rendezvous, store_, clock_, logger_}};
    client.start();

    EXPECT_TRUE(capture.send_muted());
    EXPECT_TRUE(midi.muted());
}

}  // namespace
}  // namespace vocroz::persistence
