// SPDX-License-Identifier: AGPL-3.0-only
//
// 2 つ目の remote-pa から既存のインスタンスへ引数を渡す手順（docs/adr/0007-launch-interface.md、
// docs/adr/0048-single-instance-forwarding.md）。
// 経路は ipc の名前付きパイプ（MessageChannel）で、ここには OS に依存しない部分だけを置く。
// - 渡す内容（ForwardRequest）のシリアライズとパース。パイプから届く内容は外部入力なので、
//   受け取る側のパースで検証し、検証済みの値だけを画面へ渡す
// - 2 つ目の側（ForwardSender）: 要求を送り、受け取りの応答を待つ
// - 既存の側（ForwardReceiver）: 要求をパースし、応答を返して、検証済みの要求を渡す
#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"

#include "launch_options.h"

namespace vocroz::pa_desktop {

/// 既存のインスタンスへ渡す内容。
struct ForwardRequest {
    /// 子機モードで招待の入力欄に入れる招待（--join か vocroz:// の引数のまま）。
    /// 親機モードと、招待なしの子機モードの起動では std::nullopt（前面に出すだけ）。
    std::optional<std::string> join;
    friend bool operator==(const ForwardRequest&, const ForwardRequest&) = default;
};

/// 要求のパースの失敗。
enum class ForwardParseError {
    kMalformed,  ///< 形式が違う（見出しがない、未知の行、重複）
    kBadInvite,  ///< 招待が空、長すぎる、制御文字を含む、UTF-8 として正しくない
};

/// 起動オプションから、既存のインスタンスへ渡す内容を作る。
/// @param options 検証済みの起動オプション
/// @return 渡す内容（招待だけ。言語やログの詳細度は既存のインスタンスの設定を変えない）
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] ForwardRequest forward_request_from(const LaunchOptions& options);

/// 要求を 1 メッセージの文字列にする。
/// @param request 渡す内容
/// @return パイプで送る文字列
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::string encode_forward_request(const ForwardRequest& request);

/// パイプから届いた文字列を要求に戻し、検証する。
/// @param message 届いた 1 メッセージ
/// @return 検証済みの要求。形式か招待が不正なら理由
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] common::Result<ForwardRequest, ForwardParseError> decode_forward_request(
    std::string_view message);

/// 受け取りの応答のメッセージ。
/// @return 既存のインスタンスが要求を受け取ったときに返す文字列
[[nodiscard]] std::string_view forward_ack_message() noexcept;

/// 2 つ目のインスタンスから見た、受け渡しの結果。
enum class ForwardOutcome {
    kAccepted,  ///< 既存のインスタンスが受け取った
    kNoReply,   ///< 待っても応答がなかった
    kClosed,    ///< 応答の前に経路が閉じた、または送れなかった
};

/// 2 つ目のインスタンスの側。要求を送り、応答を待つ。
/// スレッド安全性: send() と wait() は同じスレッドから呼ぶ。リスナーの呼び出しは経路の受信
/// スレッドから来てよい。
class ForwardSender final : public control_protocol::MessageListener {
public:
    /// @param channel 既存のインスタンスへの経路。このオブジェクトより長く生存させる
    explicit ForwardSender(control_protocol::MessageChannel& channel);
    /// 経路のリスナーを外す。
    ~ForwardSender() override;
    ForwardSender(const ForwardSender&) = delete;
    ForwardSender& operator=(const ForwardSender&) = delete;

    /// 要求を送る。
    /// @param request 渡す内容
    /// @return 送信を受け付けたら true
    [[nodiscard]] bool send(const ForwardRequest& request);

    /// 応答を待つ。
    /// @param timeout 待つ最長の時間
    /// @return 受け渡しの結果
    [[nodiscard]] ForwardOutcome wait(std::chrono::milliseconds timeout);

    void on_message(std::string_view message) override;
    void on_closed() override;

private:
    control_protocol::MessageChannel& channel_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<ForwardOutcome> outcome_;
};

/// 既存のインスタンスの側。経路から届いた要求を検証し、応答を返して handler に渡す。
/// スレッド安全性: リスナーの呼び出しは経路の受信スレッドから来る。handler もそのスレッドで
/// 呼ぶので、画面に触れる処理はメッセージスレッドへ移してから行う。
class ForwardReceiver final : public control_protocol::MessageListener {
public:
    /// 検証済みの要求の渡し先。
    using Handler = std::function<void(ForwardRequest)>;

    /// @param channel 待ち受けの経路。このオブジェクトより長く生存させる
    /// @param logger  不正な要求の記録先。このオブジェクトより長く生存させる
    /// @param handler 検証済みの要求の渡し先
    ForwardReceiver(control_protocol::MessageChannel& channel, common::Logger& logger,
                    Handler handler);
    /// 経路のリスナーを外す。
    ~ForwardReceiver() override;
    ForwardReceiver(const ForwardReceiver&) = delete;
    ForwardReceiver& operator=(const ForwardReceiver&) = delete;

    /// 要求をパースする。不正なら応答を返さずにログに残して捨てる（2 つ目のインスタンスは
    /// 応答がないことで失敗を知る）。招待の中身はログに出さない。
    void on_message(std::string_view message) override;

    /// 待ち受けを続けられなくなった。以降は要求を受け取れないので、ログに残すだけにする。
    void on_closed() override;

private:
    control_protocol::MessageChannel& channel_;
    common::Logger& logger_;
    Handler handler_;
};

}  // namespace vocroz::pa_desktop
