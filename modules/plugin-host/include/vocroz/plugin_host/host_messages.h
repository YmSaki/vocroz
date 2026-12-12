// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-plugin-host
// の間の制御メッセージのスキーマ（docs/adr/0063-plugin-out-of-process.md）。 pa-engine
// はホストの標準入力に依頼を、ホストは標準出力に返事と知らせを、1 行に 1 つの JSON で書く。
// 終了は、pa-engine が標準入力を閉じて知らせる。両側で同じコードを使い、スキーマを 1 か所に定義する
// （AGENTS.md 4.4）。
//
// どちらの側も、相手の書いた行は信頼境界として検証してから使う。ホストの出力は不良プラグインに
// 壊されうるし、ホストの側も、ほかの版の pa-engine から起動されることを想定する。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/common/result.h"
#include "vocroz/session/plugin_description.h"
#include "vocroz/session/ports/plugin_loader.h"

namespace vocroz::plugin_host {

/// プラグインを読み込み、受け渡し口（共有メモリと合図）につなぐ依頼。ホストに 1 回だけ送る。
struct HostLoadRequest {
    session::PluginDescription description;  ///< 読み込むプラグイン
    std::string memory_name;                 ///< pa-engine が作った共有メモリの名前
    std::string signal_name;                 ///< pa-engine が作った合図の名前

    friend bool operator==(const HostLoadRequest&, const HostLoadRequest&) = default;
};

/// プラグインの状態を取る依頼。
struct HostSaveStateRequest {
    friend bool operator==(const HostSaveStateRequest&, const HostSaveStateRequest&) = default;
};

/// プラグインの状態を戻す依頼。
struct HostRestoreStateRequest {
    std::vector<std::uint8_t> state;  ///< 同じプラグインの状態

    friend bool operator==(const HostRestoreStateRequest&,
                           const HostRestoreStateRequest&) = default;
};

/// エディターのウィンドウを開く依頼。開いていれば前面に出す。
struct HostOpenEditorRequest {
    std::string title;  ///< ウィンドウのタイトル（UTF-8）

    friend bool operator==(const HostOpenEditorRequest&, const HostOpenEditorRequest&) = default;
};

/// エディターのウィンドウを閉じる依頼。
struct HostCloseEditorRequest {
    friend bool operator==(const HostCloseEditorRequest&, const HostCloseEditorRequest&) = default;
};

/// 依頼の中身。
using HostRequestBody = std::variant<HostLoadRequest, HostSaveStateRequest, HostRestoreStateRequest,
                                     HostOpenEditorRequest, HostCloseEditorRequest>;

/// pa-engine からホストへの依頼。
struct HostRequest {
    /// 依頼の番号（1 以上）。返事に同じ番号を付けて、どの依頼の返事かを示す。
    std::uint64_t id = 0;
    HostRequestBody body;

    friend bool operator==(const HostRequest&, const HostRequest&) = default;
};

/// 読み込んで受け渡し口につなぎ、依頼を待つ状態になった。
struct HostLoadedReply {
    audio_core::PluginBusLayout layout;  ///< 読み込んだプラグインの入出力のチャンネル数
    std::size_t latency_samples = 0;  ///< プラグインが報告する処理の遅延（サンプル）

    friend bool operator==(const HostLoadedReply& a, const HostLoadedReply& b) {
        return a.layout.input_channels == b.layout.input_channels &&
               a.layout.output_channels == b.layout.output_channels &&
               a.latency_samples == b.latency_samples;
    }
};

/// 読み込めなかった。
struct HostLoadFailedReply {
    session::PluginLoadError error = session::PluginLoadError::kInstantiateFailed;

    friend bool operator==(const HostLoadFailedReply&, const HostLoadFailedReply&) = default;
};

/// 取った状態。
struct HostStateReply {
    std::vector<std::uint8_t> state;

    friend bool operator==(const HostStateReply&, const HostStateReply&) = default;
};

/// 依頼を済ませた（状態を戻した、エディターを開いた、閉じた）。
struct HostDoneReply {
    friend bool operator==(const HostDoneReply&, const HostDoneReply&) = default;
};

/// 依頼を済ませられなかった（プラグインが失敗した、順序の誤り）。
struct HostFailedReply {
    friend bool operator==(const HostFailedReply&, const HostFailedReply&) = default;
};

/// オペレーターがエディターのウィンドウを閉じた（依頼への返事ではない知らせ）。
struct HostEditorClosedNotice {
    friend bool operator==(const HostEditorClosedNotice&, const HostEditorClosedNotice&) = default;
};

/// 返事と知らせの中身。
using HostReplyBody = std::variant<HostLoadedReply, HostLoadFailedReply, HostStateReply,
                                   HostDoneReply, HostFailedReply, HostEditorClosedNotice>;

/// ホストから pa-engine への返事か知らせ。
struct HostReply {
    /// 返事なら依頼の番号、知らせなら 0。
    std::uint64_t id = 0;
    HostReplyBody body;

    friend bool operator==(const HostReply&, const HostReply&) = default;
};

/// 制御メッセージが不正な理由。
enum class HostMessageError {
    kMalformedJson,  ///< JSON として読めない
    kUnsupportedVersion,  ///< スキーマのバージョンが違う（pa-engine とホストの版の食い違い）
    kMissingField,  ///< 必須のフィールドがないか、型が違う
    kInvalidValue,  ///< 値が範囲外か、未知の種類
};

/// 依頼を 1 行の JSON にする。
/// @param request 依頼
/// @return 1 行の JSON（UTF-8）。末尾に改行を含まない
/// スレッド安全性: 純粋関数。
[[nodiscard]] std::string serialize_host_request(const HostRequest& request);

/// 依頼の行を検証して依頼にする（ホストの側）。
/// @param line 標準入力から読んだ 1 行（改行を含まない）
/// @return 依頼。不正なら理由
/// スレッド安全性: 純粋関数。
[[nodiscard]] common::Result<HostRequest, HostMessageError> parse_host_request(
    std::string_view line);

/// 返事か知らせを 1 行の JSON にする。
/// @param reply 返事か知らせ
/// @return 1 行の JSON（UTF-8）。末尾に改行を含まない
/// スレッド安全性: 純粋関数。
[[nodiscard]] std::string serialize_host_reply(const HostReply& reply);

/// 返事か知らせの行を検証する（pa-engine の側）。
/// @param line ホストの標準出力から読んだ 1 行（改行を含まない）
/// @return 返事か知らせ。不正なら理由
/// スレッド安全性: 純粋関数。
[[nodiscard]] common::Result<HostReply, HostMessageError> parse_host_reply(std::string_view line);

}  // namespace vocroz::plugin_host
