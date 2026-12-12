// SPDX-License-Identifier: AGPL-3.0-only
//
// srt_stream_publisher.h の実装。

#include "win/srt_stream_publisher.h"

// srt.h は Windows では winsock2.h と ws2tcpip.h を、それ以外では netdb.h を読むので、
// getaddrinfo() もここから使える。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include <srt.h>

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

using video::StreamFailure;
using video::VideoIoError;

/// getaddrinfo() の結果を解放する RAII。
class AddressList {
public:
    AddressList() = default;
    ~AddressList() {
        if (head_ != nullptr) {
            ::freeaddrinfo(head_);
        }
    }
    AddressList(const AddressList&) = delete;
    AddressList& operator=(const AddressList&) = delete;

    addrinfo** out() {
        return &head_;
    }
    [[nodiscard]] const addrinfo* head() const {
        return head_;
    }

private:
    addrinfo* head_ = nullptr;
};

/// SRT のソケットを閉じる RAII。
class SrtSocket {
public:
    SrtSocket() : socket_(srt_create_socket()) {}
    ~SrtSocket() {
        reset();
    }
    SrtSocket(const SrtSocket&) = delete;
    SrtSocket& operator=(const SrtSocket&) = delete;

    [[nodiscard]] SRTSOCKET get() const {
        return socket_;
    }
    [[nodiscard]] bool valid() const {
        return socket_ != SRT_INVALID_SOCK;
    }
    [[nodiscard]] SRTSOCKET release() {
        return std::exchange(socket_, SRT_INVALID_SOCK);
    }

private:
    void reset() {
        if (socket_ != SRT_INVALID_SOCK) {
            srt_close(socket_);
            socket_ = SRT_INVALID_SOCK;
        }
    }

    SRTSOCKET socket_;
};

/// 接続した SRT のソケットへ MPEG-TS を送る。
class SrtStreamPublisher final : public video::StreamPublisher {
public:
    explicit SrtStreamPublisher(SRTSOCKET socket) : socket_(socket) {}
    ~SrtStreamPublisher() override {
        srt_close(socket_);
    }
    SrtStreamPublisher(const SrtStreamPublisher&) = delete;
    SrtStreamPublisher& operator=(const SrtStreamPublisher&) = delete;

    [[nodiscard]] common::Result<void, VideoIoError> send(
        std::span<const std::uint8_t> packets) override {
        // live モードの 1 メッセージは 1316 バイトまでなので、TS のパケット 7 つずつに分けて送る。
        // 途中でバッファがいっぱいになったら残りは送らない。VideoStreamer は次の IDR フレームまで
        // 捨てるので、受信側は欠けた PES を捨てて次の IDR から表示を続ける。
        while (!packets.empty()) {
            const std::size_t length = std::min(packets.size(), kSrtChunkBytes);
            const int sent = srt_sendmsg2(socket_, reinterpret_cast<const char*>(packets.data()),
                                          static_cast<int>(length), nullptr);
            if (sent == SRT_ERROR) {
                return common::make_unexpected(srt_getlasterror(nullptr) == SRT_EASYNCSND
                                                   ? VideoIoError::kBufferFull
                                                   : VideoIoError::kConnectionFailed);
            }
            packets = packets.subspan(length);
        }
        return {};
    }

private:
    SRTSOCKET socket_;
};

// 接続を断られた理由を、外部出力の失敗の理由に直す。
StreamFailure failure_of_reject(int reason) {
    switch (reason) {
        case SRT_REJ_TIMEOUT:
        case SRT_REJ_SYSTEM:
        case SRT_REJ_UNKNOWN:
            // 応答がない、ネットワークに届かない。受信側が待ち受けていないときもここになる。
            return StreamFailure::kConnectFailed;
        default:
            // passphrase
            // の不一致（SRT_REJ_BADSECRET）、受信側が暗号化していない（SRT_REJ_UNSECURE）、
            // 受信側のアプリが断った（SRT_REJC_PREDEFINED 以上）など、受信側の判断で断られた。
            return StreamFailure::kRejected;
    }
}

// 接続の前に、ソケットに外部出力の設定を入れる。どれかを入れられなければ false。
bool configure(SRTSOCKET socket, const video::StreamTarget& target) {
    const SRT_TRANSTYPE transtype = SRTT_LIVE;
    const int latency = static_cast<int>(target.latency_ms);
    const int key_length = target.key_length == video::StreamKeyLength::kAes256 ? 32 : 16;
    const int timeout = kSrtConnectTimeoutMs;
    const bool enforced = true;
    const bool blocking = true;
    if (srt_setsockflag(socket, SRTO_TRANSTYPE, &transtype, sizeof(transtype)) == SRT_ERROR ||
        srt_setsockflag(socket, SRTO_LATENCY, &latency, sizeof(latency)) == SRT_ERROR ||
        srt_setsockflag(socket, SRTO_PBKEYLEN, &key_length, sizeof(key_length)) == SRT_ERROR ||
        srt_setsockflag(socket, SRTO_PASSPHRASE, target.passphrase.data(),
                        static_cast<int>(target.passphrase.size())) == SRT_ERROR ||
        // 受信側が暗号化していなければ接続しない（libsrt の既定と同じだが、平文で送らないことを
        // ここで固定する）。
        srt_setsockflag(socket, SRTO_ENFORCEDENCRYPTION, &enforced, sizeof(enforced)) ==
            SRT_ERROR ||
        srt_setsockflag(socket, SRTO_CONNTIMEO, &timeout, sizeof(timeout)) == SRT_ERROR ||
        srt_setsockflag(socket, SRTO_RCVSYN, &blocking, sizeof(blocking)) == SRT_ERROR) {
        return false;
    }
    if (!target.stream_id.empty() &&
        srt_setsockflag(socket, SRTO_STREAMID, target.stream_id.data(),
                        static_cast<int>(target.stream_id.size())) == SRT_ERROR) {
        return false;
    }
    return true;
}

// 接続した後、送信を待たないようにする。送信のバッファがいっぱいなら待たずに
// SRT_EASYNCSND を返させ、映像を捨てる側に倒すため。
bool make_nonblocking(SRTSOCKET socket) {
    const bool blocking = false;
    return srt_setsockflag(socket, SRTO_SNDSYN, &blocking, sizeof(blocking)) != SRT_ERROR;
}

const char* failure_text(StreamFailure failure) {
    switch (failure) {
        case StreamFailure::kResolveFailed:
            return "ホスト名を解決できない";
        case StreamFailure::kConnectFailed:
            return "受信側が応答しない";
        case StreamFailure::kRejected:
            return "受信側に断られた";
        case StreamFailure::kConnectionLost:
            return "接続が切れた";
        case StreamFailure::kEncoderUnavailable:
            return "エンコーダーがない";
        case StreamFailure::kEncodeFailed:
            return "エンコードに失敗した";
        case StreamFailure::kDeviceLost:
            return "GPU のデバイスが失われた";
    }
    return "不明";
}

}  // namespace

SrtStreamPublisherFactory::SrtStreamPublisherFactory(common::Logger& logger)
    : logger_(logger), started_(srt_startup() >= 0) {
    if (!started_) {
        logger_.log(common::LogLevel::kError, "外部出力: libsrt を初期化できない");
    }
}

SrtStreamPublisherFactory::~SrtStreamPublisherFactory() {
    if (started_) {
        srt_cleanup();
    }
}

common::Result<std::unique_ptr<video::StreamPublisher>, StreamFailure>
SrtStreamPublisherFactory::connect(const video::StreamTarget& target) {
    if (!started_) {
        return common::make_unexpected(StreamFailure::kConnectFailed);
    }
    AddressList addresses;
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    const std::string port = std::to_string(target.port);
    if (::getaddrinfo(target.host.c_str(), port.c_str(), &hints, addresses.out()) != 0 ||
        addresses.head() == nullptr) {
        logger_.log(common::LogLevel::kWarning, "外部出力: 接続できない（ホスト名を解決できない）");
        return common::make_unexpected(StreamFailure::kResolveFailed);
    }

    StreamFailure failure = StreamFailure::kConnectFailed;
    int attempts = 0;
    for (const addrinfo* address = addresses.head();
         address != nullptr && attempts < kSrtMaxConnectAttempts; address = address->ai_next) {
        ++attempts;
        SrtSocket socket;
        if (!socket.valid() || !configure(socket.get(), target)) {
            failure = StreamFailure::kConnectFailed;
            continue;
        }
        if (srt_connect(socket.get(), address->ai_addr, static_cast<int>(address->ai_addrlen)) ==
            SRT_ERROR) {
            failure = failure_of_reject(srt_getrejectreason(socket.get()));
            if (failure == StreamFailure::kRejected) {
                // 受信側には届いているので、ほかのアドレスを試しても同じ答えになる。
                break;
            }
            continue;
        }
        if (!make_nonblocking(socket.get())) {
            failure = StreamFailure::kConnectFailed;
            continue;
        }
        logger_.log(common::LogLevel::kInfo, "外部出力: 受信側に接続した");
        return std::unique_ptr<video::StreamPublisher>(
            std::make_unique<SrtStreamPublisher>(socket.release()));
    }
    logger_.log(common::LogLevel::kWarning,
                std::string("外部出力: 接続できない（") + failure_text(failure) + "）");
    return common::make_unexpected(failure);
}

}  // namespace vocroz::video_io
