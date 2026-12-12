// SPDX-License-Identifier: AGPL-3.0-only
//
// write_diagnostic_report() と create_diagnostic_report() の実装。

#include "vocroz/persistence/diagnostic_report.h"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <system_error>
#include <utility>

#include "atomic_file.h"
#include "detail/durable_io.h"
#include "detail/time_format.h"
#include "persistence_constants.h"
#include "secret_masker.h"
#include "settings_codec.h"

namespace vocroz::persistence {
namespace {

constexpr std::string_view kMaskedName = "<masked>";

// 表示名とセッション名は自由な文字列で、形からは伏せられないので値ごと伏せる。
// 空かどうかは調査に役立つので、空のときは空のまま残す。
void mask_free_text(std::string& text) {
    if (!text.empty()) {
        text = kMaskedName;
    }
}

// 数字とピリオドだけの文字列か（IPv4 アドレスの表記）。値の正しさは問わず、ホスト名と
// 見分けるだけに使う。
bool is_ipv4_literal(std::string_view text) {
    return !text.empty() &&
           std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
}

template <typename Settings, typename Decode, typename Encode, typename Mask>
std::string describe_settings(const std::filesystem::path& path, Decode decode, Encode encode,
                              Mask mask) {
    const AtomicFile file{path};
    const auto current = file.read_current();
    if (!current) {
        return "（読めませんでした）\n";
    }
    if (!current.value()) {
        return "（ありません）\n";
    }
    auto settings = decode(*current.value());
    if (!settings) {
        const auto backup = file.read_backup();
        const bool backup_ok = backup && backup.value() && decode(*backup.value()).has_value();
        return backup_ok ? "（壊れています。バックアップは正常です）\n"
                         : "（壊れています。正常なバックアップはありません）\n";
    }
    mask(*settings);
    return mask_sensitive_text(encode(*settings));
}

struct LogFile {
    std::filesystem::path path;
    std::filesystem::file_time_type modified;
    std::uintmax_t size = 0;
};

// *.log を新しい順に並べる。
std::vector<LogFile> list_logs(const std::filesystem::path& directory) {
    std::vector<LogFile> logs;
    std::error_code ec;
    for (std::filesystem::directory_iterator it{directory, ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".log") {
            continue;
        }
        LogFile log{it->path(), it->last_write_time(ec), it->file_size(ec)};
        if (!ec) {
            logs.push_back(std::move(log));
        }
    }
    std::sort(logs.begin(), logs.end(),
              [](const LogFile& a, const LogFile& b) { return a.modified > b.modified; });
    return logs;
}

// ファイルの末尾から limit バイトまでを読む。新しいログほど末尾にあるため。
std::optional<std::string> read_tail(const std::filesystem::path& path, std::uintmax_t size,
                                     std::uintmax_t limit) {
    std::ifstream in{path, std::ios::binary};
    if (!in) {
        return std::nullopt;
    }
    if (size > limit) {
        in.seekg(static_cast<std::streamoff>(size - limit));
    }
    std::string content{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    if (in.bad()) {
        return std::nullopt;
    }
    return content;
}

// クラッシュダンプは名前と大きさだけを書く。名前はプロセス名と作成の日時なので、どのプロセスが
// いつ落ちたかがわかる。中身は音声や鍵を含みうるので入れず、サポートが求めたときだけ利用者が
// 選んで送る（docs/adr/0008-runtime-behavior.md）。
std::string describe_crash_dumps(const std::filesystem::path& directory) {
    std::string out = "== クラッシュダンプ ==\n";
    std::vector<std::pair<std::string, std::uintmax_t>> dumps;
    std::error_code ec;
    for (std::filesystem::directory_iterator it{directory, ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != kCrashDumpExtension) {
            continue;
        }
        const auto size = it->file_size(ec);
        dumps.emplace_back(it->path().filename().string(), ec ? 0 : size);
        ec.clear();
    }
    if (dumps.empty()) {
        return out + "（ありません）\n";
    }
    // 名前は <プロセス名>-<日時>-<pid> なので、降順に並べるとプロセスごとに新しい順になる。
    std::sort(dumps.begin(), dumps.end(), [](const auto& a, const auto& b) { return a > b; });
    out +=
        "中身は入れていません。ダンプには音声や鍵が含まれることがあるため、サポートから求められた"
        "ときだけ、データフォルダの crash フォルダから選んで送ってください。\n";
    const auto shown = std::min(dumps.size(), kMaxReportCrashDumps);
    for (std::size_t i = 0; i < shown; ++i) {
        out += mask_sensitive_text(dumps[i].first) + " (" + std::to_string(dumps[i].second) +
               " バイト)\n";
    }
    if (dumps.size() > shown) {
        out += "（ほかに " + std::to_string(dumps.size() - shown) + " 件）\n";
    }
    return out;
}

// レポートのファイルの名前か（接頭辞と拡張子が一致し、その間が空でない）。
bool is_report_name(std::string_view name) {
    return name.size() > kDiagnosticReportPrefix.size() + kDiagnosticReportExtension.size() &&
           name.starts_with(kDiagnosticReportPrefix) && name.ends_with(kDiagnosticReportExtension);
}

// 古いレポートを消し、名前の新しい順に keep 件だけを残す。消せなくてもレポートの作成は
// 失敗にしない（次に作るときにもう一度消す）。
void remove_stale_reports(const std::filesystem::path& directory, std::size_t keep) {
    std::vector<std::string> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it{directory, ec}, end; !ec && it != end;
         it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (it->is_regular_file(ec) && is_report_name(name)) {
            names.push_back(name);
        }
    }
    if (names.size() <= keep) {
        return;
    }
    std::sort(names.begin(), names.end(), std::greater<>{});
    for (auto it = names.begin() + static_cast<std::ptrdiff_t>(keep); it != names.end(); ++it) {
        std::filesystem::remove(directory / *it, ec);
    }
}

std::string describe_logs(const std::filesystem::path& directory) {
    const auto logs = list_logs(directory);
    // 新しいログから上限まで選び、読みやすいよう古い順に並べ直して書く。
    std::vector<std::string> sections;
    std::uintmax_t remaining = kMaxReportLogBytes;
    for (const auto& log : logs) {
        if (remaining == 0) {
            break;
        }
        std::string section = "== ログ: " + log.path.filename().string() + " ==\n";
        if (const auto content = read_tail(log.path, log.size, remaining)) {
            if (log.size > remaining) {
                section += "（大きさの上限のため、末尾だけを入れています）\n";
            }
            remaining -= std::min(remaining, static_cast<std::uintmax_t>(content->size()));
            section += mask_sensitive_text(*content);
        } else {
            section += "（読めませんでした）\n";
        }
        if (section.back() != '\n') {
            section += '\n';
        }
        sections.push_back(std::move(section));
    }
    if (sections.empty()) {
        return "== ログ ==\n（ありません）\n";
    }
    std::string out;
    for (const auto& section : std::views::reverse(sections)) {
        out += section;
    }
    return out;
}

}  // namespace

common::Result<void, DiagnosticReportError> write_diagnostic_report(
    const DiagnosticReportInput& input, const std::filesystem::path& output) {
    std::string report = "VOCROZ 診断レポート\n";
    report += "作成: " + detail::format_utc_timestamp(input.created_at) + "\n";
    report += "バージョン: " + mask_sensitive_text(input.product_version) + "\n";
    report += "== 環境 ==\n";
    for (const auto& line : input.environment) {
        report += mask_sensitive_text(line) + "\n";
    }
    report += "== 親機の設定 ==\n";
    report += describe_settings<session::HostSettings>(
        input.data_dir / kHostSettingsFileName, decode_host_settings, encode_host_settings,
        [](session::HostSettings& s) {
            // バス、出力、音源の名前もオペレーターが自由に付けるので、人名が入りうる。
            mask_free_text(s.session_name);
            for (auto& instrument : s.routing.instruments) {
                mask_free_text(instrument.name);
            }
            for (auto& bus : s.routing.buses) {
                mask_free_text(bus.name);
            }
            for (auto& extra_output : s.routing.outputs) {
                mask_free_text(extra_output.name);
            }
            // 映像のソースとシーンの名前、静止画のファイル名、ウィンドウのタイトル（文書の名前や
            // メールの件名が入りうる）、録音のフォルダも自由な文字列なので伏せる。実行ファイル名と
            // モニターのデバイス名は利用者が付ける名前ではないので残す。
            mask_free_text(s.recorder.folder);
            for (auto& source : s.video.sources) {
                mask_free_text(source.config.name);
                mask_free_text(source.config.path);
                mask_free_text(source.config.window_title);
            }
            for (auto& scene : s.video.scenes) {
                mask_free_text(scene.config.name);
            }
            // 外部出力の宛先は、IPv4 アドレスならグローバルなものだけを後で伏せ、LAN の宛先は
            // 調査に要るので残す。ホスト名は自宅や団体の名前が入りうるので値ごと伏せる。
            if (!is_ipv4_literal(s.external_output.host)) {
                mask_free_text(s.external_output.host);
            }
            // 映像の外部出力の宛先も同じ規則で伏せる。ポートは宛先がわからなければ誰の所か
            // わからず、取り違えの調査に要るので残す。stream ID は配信サービスの鍵を入れる受信側が
            // あるので値ごと伏せる。passphrase は SecretStore にあり、設定には入らない。
            if (!is_ipv4_literal(s.video_output.host)) {
                mask_free_text(s.video_output.host);
            }
            mask_free_text(s.video_output.stream_id);
        });
    report += "== 子機の設定 ==\n";
    report += describe_settings<session::ClientSettings>(
        input.data_dir / kClientSettingsFileName, decode_client_settings, encode_client_settings,
        [](session::ClientSettings& s) {
            mask_free_text(s.display_name);
            // MIDI 入力ポートの ID は JUCE の識別子で、Windows ではデバイスのパス（USB の
            // シリアル番号を含みうる）や、利用者が付けた機器の名前が入るので伏せる。選んで
            // いるかどうかは調査に役立つので、未選択（null）はそのまま残す。
            if (s.midi_input_id) {
                mask_free_text(*s.midi_input_id);
            }
        });
    if (!input.crash_dir.empty()) {
        report += describe_crash_dumps(input.crash_dir);
    }
    report += describe_logs(input.log_dir);

    if (!detail::write_file_durably(output, report)) {
        return common::make_unexpected(DiagnosticReportError::kWriteFailed);
    }
    return {};
}

common::Result<std::filesystem::path, DiagnosticReportError> create_diagnostic_report(
    const DiagnosticReportInput& input, const std::filesystem::path& directory) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        return common::make_unexpected(DiagnosticReportError::kWriteFailed);
    }
    auto output = directory / (std::string{kDiagnosticReportPrefix} +
                               detail::format_utc_file_stamp(input.created_at) +
                               std::string{kDiagnosticReportExtension});
    if (auto written = write_diagnostic_report(input, output); !written) {
        return common::make_unexpected(written.error());
    }
    remove_stale_reports(directory, kDiagnosticReportsKept);
    return output;
}

}  // namespace vocroz::persistence
