// SPDX-License-Identifier: AGPL-3.0-only
//
// write_diagnostic_report() と create_diagnostic_report() のテスト。表示名とセッション名を値ごと
// 伏せ、ログの秘密情報を伏せ、保存した静的鍵を入れず、壊れた設定やログがなくてもレポートを書けること、
// クラッシュダンプは一覧だけを入れて中身を入れないこと、招待トークン、鍵、個人情報がレポートに
// 残らないことを確かめる。

#include "vocroz/persistence/diagnostic_report.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/persistence/factories.h"

#include "fakes/fake_data_protector.h"
#include "fakes/fake_logger.h"
#include "json_settings_store.h"
#include "persistence_constants.h"
#include "secret_file_store.h"
#include "support/temp_directory.h"

namespace vocroz::persistence {
namespace {

class DiagnosticReportTest : public ::testing::Test {
protected:
    DiagnosticReportInput input() const {
        using namespace std::chrono;
        DiagnosticReportInput in;
        in.created_at = sys_days{2026y / November / 8};
        in.product_version = "VOCROZ 0.1.0";
        in.environment = {"OS: Windows 11 23H2", R"(data: C:\Users\taro\AppData\Local\VOCROZ)"};
        in.data_dir = dir_.path();
        in.log_dir = dir_.path() / "logs";
        in.crash_dir = dir_.path() / "crash";
        return in;
    }

    std::string write_report() const {
        const auto output = dir_.path() / "report.txt";
        EXPECT_TRUE(write_diagnostic_report(input(), output));
        return read_text(output);
    }

    static bool contains(const std::string& text, std::string_view part) {
        return text.find(part) != std::string::npos;
    }

    TempDirectory dir_;
    common::FakeLogger logger_;
};

TEST_F(DiagnosticReportTest, IncludesVersionEnvironmentAndCreationTime) {
    const auto report = write_report();
    EXPECT_TRUE(contains(report, "VOCROZ 0.1.0"));
    EXPECT_TRUE(contains(report, "OS: Windows 11 23H2"));
    EXPECT_TRUE(contains(report, "2026-11-08T00:00:00.000Z"));
    EXPECT_TRUE(contains(report, R"(C:\Users\<user>\AppData)"));
    EXPECT_FALSE(contains(report, "taro"));
}

TEST_F(DiagnosticReportTest, MasksNamesButKeepsOtherSettings) {
    JsonSettingsStore store{dir_.path(), logger_};
    session::HostSettings host;
    host.session_name = "山田家の合奏";
    host.output_device_id = "speaker-1";
    host.master_gain_db = -6.0;
    host.routing.buses.push_back(
        control_protocol::RoutingBus{"bus-1", "山田さんの返し", control_protocol::BusKind::kCue});
    host.routing.outputs.push_back(control_protocol::RoutingOutput{"out-1", "山田 IEM", 2});
    ASSERT_TRUE(store.save_host(host));
    session::ClientSettings client;
    client.display_name = "Vo. 山田";
    ASSERT_TRUE(store.save_client(client));

    const auto report = write_report();
    EXPECT_FALSE(contains(report, "山田"));
    EXPECT_TRUE(contains(report, "<masked>"));
    EXPECT_TRUE(contains(report, "speaker-1"));
    EXPECT_TRUE(contains(report, "-6.0"));
    EXPECT_TRUE(contains(report, "bus-1"));
}

TEST_F(DiagnosticReportTest, DescribesCorruptedAndMissingSettings) {
    write_text(dir_.path() / "host-settings.json", "garbage");
    const auto report = write_report();
    EXPECT_TRUE(contains(report, "壊れています。正常なバックアップはありません"));
    EXPECT_TRUE(contains(report, "（ありません）"));
}

TEST_F(DiagnosticReportTest, IncludesMaskedLogsOldestFirst) {
    std::filesystem::create_directories(dir_.path() / "logs");
    write_text(dir_.path() / "logs" / "pa-engine.1.log", "old line\n");
    write_text(dir_.path() / "logs" / "pa-engine.log",
               "new line peer 198.51.100.4 code ABCDE-12345\n");
    // 更新時刻で新旧を決めるので、明示的にずらす。
    const auto now = std::filesystem::file_time_type::clock::now();
    std::filesystem::last_write_time(dir_.path() / "logs" / "pa-engine.1.log",
                                     now - std::chrono::hours{1});
    std::filesystem::last_write_time(dir_.path() / "logs" / "pa-engine.log", now);
    write_text(dir_.path() / "logs" / "notes.txt", "not a log");

    const auto report = write_report();
    const auto old_at = report.find("old line");
    const auto new_at = report.find("new line");
    ASSERT_NE(old_at, std::string::npos);
    ASSERT_NE(new_at, std::string::npos);
    EXPECT_LT(old_at, new_at);
    EXPECT_FALSE(contains(report, "198.51.100.4"));
    EXPECT_FALSE(contains(report, "ABCDE-12345"));
    EXPECT_FALSE(contains(report, "not a log"));
}

TEST_F(DiagnosticReportTest, ExcludesSavedStaticKeys) {
    // 印字できる値にして、生のバイト列のままでもレポートに入ったら見つけられるようにする。
    std::array<std::uint8_t, 32> key{};
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<std::uint8_t>('A' + i);
    }
    SecretFileStore secrets{dir_.path() / kSecretsDirectoryName,
                            std::make_unique<FakeDataProtector>()};
    ASSERT_TRUE(secrets.save(session::SecretSlot::kClientStaticKey, key));
    ASSERT_TRUE(secrets.save(session::SecretSlot::kHostStaticKey, key));
    std::string hex;
    for (const auto byte : key) {
        constexpr std::string_view kDigits = "0123456789abcdef";
        hex.push_back(kDigits[byte >> 4]);
        hex.push_back(kDigits[byte & 0x0F]);
    }
    // 書く側の規則を破って鍵がログに出てしまっても、レポートでは伏せる（多層防御）。
    std::filesystem::create_directories(dir_.path() / "logs");
    write_text(dir_.path() / "logs" / "remote-pa.log", "client key " + hex + "\n");

    const auto report = write_report();
    EXPECT_FALSE(contains(report, hex));
    EXPECT_FALSE(contains(report, std::string(key.begin(), key.end())));
    // 暗号化して保存したファイルの中身も入れない。
    std::string sealed;
    for (const auto byte : key) {
        sealed.push_back(static_cast<char>(~byte));
    }
    EXPECT_FALSE(contains(report, sealed));
    EXPECT_FALSE(contains(report, "static-key"));
}

TEST_F(DiagnosticReportTest, WritesReportWithoutLogs) {
    const auto report = write_report();
    EXPECT_TRUE(contains(report, "== ログ ==\n（ありません）"));
}

TEST_F(DiagnosticReportTest, FailsWhenOutputCannotBeWritten) {
    const auto result = write_diagnostic_report(input(), dir_.path() / "missing" / "report.txt");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), DiagnosticReportError::kWriteFailed);
}

TEST_F(DiagnosticReportTest, ListsCrashDumpsWithoutTheirContents) {
    std::filesystem::create_directories(dir_.path() / "crash");
    write_text(dir_.path() / "crash" / "pa-engine-20261101-120000-42.dmp", "DUMP-PAYLOAD-1");
    write_text(dir_.path() / "crash" / "pa-engine-20261102-120000-43.dmp", "DUMP-PAYLOAD-22");
    write_text(dir_.path() / "crash" / "readme.txt", "not a dump");

    const auto report = write_report();
    const auto newer = report.find("pa-engine-20261102-120000-43.dmp (15 バイト)");
    const auto older = report.find("pa-engine-20261101-120000-42.dmp (14 バイト)");
    ASSERT_NE(newer, std::string::npos);
    ASSERT_NE(older, std::string::npos);
    EXPECT_LT(newer, older);
    EXPECT_FALSE(contains(report, "DUMP-PAYLOAD"));
    EXPECT_FALSE(contains(report, "readme.txt"));
    EXPECT_TRUE(contains(report, "中身は入れていません"));
}

TEST_F(DiagnosticReportTest, SaysSoWhenThereAreNoCrashDumps) {
    const auto report = write_report();
    EXPECT_TRUE(contains(report, "== クラッシュダンプ ==\n（ありません）"));
}

TEST_F(DiagnosticReportTest, OmitsCrashSectionWithoutCrashFolder) {
    auto in = input();
    in.crash_dir.clear();
    const auto output = dir_.path() / "report.txt";
    ASSERT_TRUE(write_diagnostic_report(in, output));
    EXPECT_FALSE(contains(read_text(output), "クラッシュダンプ"));
}

// 利用者がサポートへ送るファイルに、招待トークン、鍵、個人情報が残らないことを、データフォルダに
// それらがそろった状態から確かめる。
TEST_F(DiagnosticReportTest, ExcludesInviteTokensKeysAndPersonalInformation) {
    JsonSettingsStore store{dir_.path(), logger_};
    session::HostSettings host;
    host.session_name = "山田家の合奏";
    host.recorder.folder = R"(D:\山田バンド\録音)";
    host.external_output.host = "yamada-home.example.net";
    session::SavedVideoSource source;
    source.id = "source-1";
    source.config.name = "山田のカメラ";
    source.config.kind = control_protocol::VideoSourceKind::kWindow;
    source.config.window_executable = "obs64.exe";
    source.config.window_title = "山田様への請求書.xlsx - Excel";
    host.video.sources.push_back(source);
    session::SavedVideoScene scene;
    scene.id = "scene-1";
    scene.config.name = "山田ソロ";
    host.video.scenes.push_back(scene);
    ASSERT_TRUE(store.save_host(host));
    session::ClientSettings client;
    client.display_name = "Vo. 山田";
    ASSERT_TRUE(store.save_client(client));

    // 秘密情報のファイルとクラッシュダンプは、中身がそのまま入ってはならない。
    std::filesystem::create_directories(dir_.path() / "secrets");
    write_text(dir_.path() / "secrets" / "host-static-key.bin", "SECRET-STATIC-KEY-BYTES");
    std::filesystem::create_directories(dir_.path() / "crash");
    write_text(dir_.path() / "crash" / "remote-pa-20261101-120000-7.dmp", "RAW-PCM-AND-KEY-BYTES");

    // ログには書く側の規則で入らないはずのものが、万一入っていた場合を置く。
    std::filesystem::create_directories(dir_.path() / "logs");
    write_text(dir_.path() / "logs" / "pa-engine.log",
               "invite https://vocroz.example/join#ABCDE-12345-HV1EB-G480K-HBQ9Y-T4ATF-4QY32\n"
               "code 7Z9QK-M3XRT\n"
               "srtp key Zm9vYmFyYmF6cXV4LWJhc2U2NHVybF9zYWZlXzI1Ng\n"
               "static 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
               "peer 203.0.113.7:49152 lan 192.168.1.20\n"
               R"(media C:\Users\taro.yamada\Music)"
               "\n");

    const auto report = write_report();
    for (const std::string_view leaked :
         {"山田", "yamada", "請求書", "ABCDE-12345", "HV1EB", "7Z9QK-M3XRT", "Zm9vYmFyYmF6cXV4",
          "0123456789abcdef0123", "203.0.113.7", "taro", "SECRET-STATIC-KEY-BYTES",
          "RAW-PCM-AND-KEY-BYTES"}) {
        EXPECT_FALSE(contains(report, leaked)) << leaked;
    }
    // 調査に要る値は残る。
    EXPECT_TRUE(contains(report, "obs64.exe"));
    EXPECT_TRUE(contains(report, "192.168.1.20"));
    EXPECT_TRUE(contains(report, "remote-pa-20261101-120000-7.dmp"));
}

TEST_F(DiagnosticReportTest, KeepsLanAddressOfExternalOutput) {
    JsonSettingsStore store{dir_.path(), logger_};
    session::HostSettings host;
    host.external_output.host = "192.168.10.5";
    ASSERT_TRUE(store.save_host(host));
    EXPECT_TRUE(contains(write_report(), "192.168.10.5"));
}

// 映像の外部出力の宛先のホスト名と stream ID（配信の鍵が入りうる）、子機の MIDI 入力ポートの ID
// （デバイスのパスや機器の名前が入る）を伏せ、ポートと LAN の宛先は調査のために残す。
TEST_F(DiagnosticReportTest, MasksVideoOutputDestinationAndClientMidiInput) {
    JsonSettingsStore store{dir_.path(), logger_};
    session::HostSettings host;
    host.video_output.host = "yamada-stream.example.net";
    host.video_output.port = 9123;
    host.video_output.stream_id = "live/yamada-STREAM-KEY-0042";
    ASSERT_TRUE(store.save_host(host));
    session::ClientSettings client;
    client.midi_input_id =
        R"(\\?\usb#vid_0582&pid_0000#SERIAL-0042#{6994ad04-93ef-11d0-a3cc-00a0c9223196}\yamada-keys)";
    ASSERT_TRUE(store.save_client(client));

    const auto report = write_report();
    for (const std::string_view leaked : {"yamada", "STREAM-KEY", "SERIAL-0042", "vid_0582"}) {
        EXPECT_FALSE(contains(report, leaked)) << leaked;
    }
    EXPECT_TRUE(contains(report, "9123"));
}

TEST_F(DiagnosticReportTest, KeepsLanAddressOfVideoOutputAndUnselectedMidiInput) {
    JsonSettingsStore store{dir_.path(), logger_};
    session::HostSettings host;
    host.video_output.host = "192.168.10.6";
    ASSERT_TRUE(store.save_host(host));
    ASSERT_TRUE(store.save_client(session::ClientSettings{}));

    const auto report = write_report();
    EXPECT_TRUE(contains(report, "192.168.10.6"));
    EXPECT_TRUE(contains(report, R"("midi_input_id": null)"));
}

TEST_F(DiagnosticReportTest, CreatesReportNamedByCreationTime) {
    using namespace std::chrono;
    auto in = input();
    in.created_at = sys_days{2026y / December / 12} + 9h + 8min + 7s;
    const auto directory = diagnostic_report_directory(dir_.path());

    const auto created = create_diagnostic_report(in, directory);
    ASSERT_TRUE(created);
    EXPECT_EQ(created.value(), directory / "vocroz-diagnostic-20261212-090807.txt");
    EXPECT_TRUE(contains(read_text(created.value()), "VOCROZ 診断レポート"));
}

TEST_F(DiagnosticReportTest, KeepsOnlyTheNewestReportsAndOtherFiles) {
    using namespace std::chrono;
    const auto directory = diagnostic_report_directory(dir_.path());
    std::filesystem::create_directories(directory);
    write_text(directory / "notes.txt", "user file");
    auto in = input();
    const sys_days day = 2026y / December / 12;
    for (int i = 0; i < 7; ++i) {
        in.created_at = day + minutes{i};
        ASSERT_TRUE(create_diagnostic_report(in, directory));
    }

    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator{directory}) {
        names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    const std::vector<std::string> expected{
        "notes.txt",
        "vocroz-diagnostic-20261212-000200.txt",
        "vocroz-diagnostic-20261212-000300.txt",
        "vocroz-diagnostic-20261212-000400.txt",
        "vocroz-diagnostic-20261212-000500.txt",
        "vocroz-diagnostic-20261212-000600.txt",
    };
    EXPECT_EQ(names, expected);
}

TEST_F(DiagnosticReportTest, CreateFailsWhenFolderCannotBeMade) {
    // 同じ名前のファイルがあると、フォルダを作れない。
    write_text(dir_.path() / "diagnostics", "file in the way");
    const auto created = create_diagnostic_report(input(), dir_.path() / "diagnostics");
    ASSERT_FALSE(created);
    EXPECT_EQ(created.error(), DiagnosticReportError::kWriteFailed);
}

}  // namespace
}  // namespace vocroz::persistence
