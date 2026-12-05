// SPDX-License-Identifier: AGPL-3.0-only
//
// instance_forwarding.h の実装。
//
// 要求の形式（UTF-8 のテキスト、行は LF で区切る）:
//   vocroz-forward/1
//   join=<招待>        ← 招待があるときだけ
// 応答は `vocroz-forward/1 ok` の 1 行。
// JSON にしないのは、remote-pa の組み立てでは JSON のライブラリを使わない（AGENTS.md 4.2）うえ、
// 渡すのが招待 1 つだけで、行の形式で足りるため。

#include "instance_forwarding.h"

#include <cstddef>
#include <utility>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::pa_desktop {
namespace {

constexpr std::string_view kHeader = "vocroz-forward/1";
constexpr std::string_view kAck = "vocroz-forward/1 ok";
constexpr std::string_view kJoinKey = "join=";

// UTF-8 として正しいか（過長な表現、サロゲート、U+10FFFF 超を拒否する）。
// UI へ渡す JSON は不正な UTF-8 を置き換えるが、受け取る入口で拒否しておく。
bool is_valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::size_t length = 0;
        unsigned int min = 0;
        unsigned int code = 0;
        if (lead < 0x80U) {
            ++i;
            continue;
        }
        if ((lead & 0xE0U) == 0xC0U) {
            length = 2;
            min = 0x80U;
            code = lead & 0x1FU;
        } else if ((lead & 0xF0U) == 0xE0U) {
            length = 3;
            min = 0x800U;
            code = lead & 0x0FU;
        } else if ((lead & 0xF8U) == 0xF0U) {
            length = 4;
            min = 0x10000U;
            code = lead & 0x07U;
        } else {
            return false;
        }
        if (i + length > text.size()) {
            return false;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0U) != 0x80U) {
                return false;
            }
            code = (code << 6U) | (next & 0x3FU);
        }
        if (code < min || code > 0x10FFFFU || (code >= 0xD800U && code <= 0xDFFFU)) {
            return false;
        }
        i += length;
    }
    return true;
}

// 招待の入力欄にそのまま入れてよい文字列か。中身（招待コードの形式）は参加のときに session が
// 確かめるので、ここでは長さと文字の種類だけを見る。制御文字は行の区切りを偽装できるうえ、
// 入力欄に入れても意味がないので拒否する。
bool is_acceptable_invite(std::string_view invite) {
    if (invite.empty() || invite.size() > control_protocol::kMaxInviteBytes) {
        return false;
    }
    for (const char c : invite) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20U || byte == 0x7FU) {
            return false;
        }
    }
    return is_valid_utf8(invite);
}

}  // namespace

ForwardRequest forward_request_from(const LaunchOptions& options) {
    return ForwardRequest{.join = options.join};
}

std::string encode_forward_request(const ForwardRequest& request) {
    std::string message{kHeader};
    if (request.join) {
        message.push_back('\n');
        message.append(kJoinKey);
        message.append(*request.join);
    }
    return message;
}

common::Result<ForwardRequest, ForwardParseError> decode_forward_request(std::string_view message) {
    const auto first_end = message.find('\n');
    if (message.substr(0, first_end) != kHeader) {
        return common::make_unexpected(ForwardParseError::kMalformed);
    }
    ForwardRequest request;
    if (first_end == std::string_view::npos) {
        return request;
    }
    const std::string_view line = message.substr(first_end + 1);
    // 2 行目は招待だけ。それ以外の行と、3 行目以降（招待の重複を含む）は受け付けない。
    if (!line.starts_with(kJoinKey) || line.find('\n') != std::string_view::npos) {
        return common::make_unexpected(ForwardParseError::kMalformed);
    }
    const std::string_view invite = line.substr(kJoinKey.size());
    if (!is_acceptable_invite(invite)) {
        return common::make_unexpected(ForwardParseError::kBadInvite);
    }
    request.join = std::string{invite};
    return request;
}

std::string_view forward_ack_message() noexcept {
    return kAck;
}

ForwardSender::ForwardSender(control_protocol::MessageChannel& channel) : channel_(channel) {
    channel_.set_listener(this);
}

ForwardSender::~ForwardSender() {
    channel_.set_listener(nullptr);
}

bool ForwardSender::send(const ForwardRequest& request) {
    if (!channel_.send(encode_forward_request(request))) {
        const std::lock_guard lock{mutex_};
        outcome_ = outcome_.value_or(ForwardOutcome::kClosed);
        return false;
    }
    return true;
}

ForwardOutcome ForwardSender::wait(std::chrono::milliseconds timeout) {
    std::unique_lock lock{mutex_};
    changed_.wait_for(lock, timeout, [this] { return outcome_.has_value(); });
    return outcome_.value_or(ForwardOutcome::kNoReply);
}

void ForwardSender::on_message(std::string_view message) {
    if (message != kAck) {
        return;
    }
    {
        const std::lock_guard lock{mutex_};
        outcome_ = outcome_.value_or(ForwardOutcome::kAccepted);
    }
    changed_.notify_all();
}

void ForwardSender::on_closed() {
    {
        const std::lock_guard lock{mutex_};
        outcome_ = outcome_.value_or(ForwardOutcome::kClosed);
    }
    changed_.notify_all();
}

ForwardReceiver::ForwardReceiver(control_protocol::MessageChannel& channel, common::Logger& logger,
                                 Handler handler)
    : channel_(channel), logger_(logger), handler_(std::move(handler)) {
    channel_.set_listener(this);
}

ForwardReceiver::~ForwardReceiver() {
    channel_.set_listener(nullptr);
}

void ForwardReceiver::on_message(std::string_view message) {
    auto request = decode_forward_request(message);
    if (!request) {
        logger_.log(common::LogLevel::kWarning,
                    "2 つ目の起動から渡された引数の形式が正しくないため、捨てました");
        return;
    }
    // 応答は受け取ったことだけを表す。2 つ目のインスタンスは応答を受けたら終了してよい。
    if (!channel_.send(kAck)) {
        logger_.log(common::LogLevel::kWarning, "2 つ目の起動へ応答を返せませんでした");
    }
    logger_.log(common::LogLevel::kInfo, "2 つ目の起動から引数を受け取りました");
    handler_(std::move(request).value());
}

void ForwardReceiver::on_closed() {
    logger_.log(common::LogLevel::kWarning,
                "2 つ目の起動からの引数の待ち受けが止まりました。以降は前面に出せません");
}

}  // namespace vocroz::pa_desktop
