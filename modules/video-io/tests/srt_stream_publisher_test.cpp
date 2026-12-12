// SPDX-License-Identifier: AGPL-3.0-only
//
// SrtStreamPublisherFactory の単体テスト。同じプロセスの中に libsrt の listener（受信側の代わり）を
// 127.0.0.1 で立て、caller として接続し、暗号化した live モードで MPEG-TS が届くことと、
// passphrase の不一致、暗号化していない受信側、待ち受けのない宛先、解決できないホスト名を
// それぞれの理由で失敗にすることを確かめる。

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <srt.h>

#include "vocroz/video_io/factories.h"

#include "fakes/fake_logger.h"

namespace vocroz::video_io {
namespace {

using video::StreamFailure;
using video::StreamKeyLength;
using video::StreamTarget;

constexpr char kPassphrase[] = "vocroz-loopback-secret";
constexpr char kStreamId[] = "#!::r=live/test,m=publish";
constexpr std::size_t kTsPacket = 188;

/// 受信側の代わりに 127.0.0.1 で待ち受ける libsrt の listener。
class Listener {
public:
    explicit Listener(const std::string& passphrase, int key_length = 0)
        : socket_(srt_create_socket()) {
        const SRT_TRANSTYPE transtype = SRTT_LIVE;
        srt_setsockflag(socket_, SRTO_TRANSTYPE, &transtype, sizeof(transtype));
        if (!passphrase.empty()) {
            srt_setsockflag(socket_, SRTO_PASSPHRASE, passphrase.data(),
                            static_cast<int>(passphrase.size()));
        }
        if (key_length != 0) {
            srt_setsockflag(socket_, SRTO_PBKEYLEN, &key_length, sizeof(key_length));
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = 0;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        EXPECT_NE(srt_bind(socket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)),
                  SRT_ERROR);
        EXPECT_NE(srt_listen(socket_, 1), SRT_ERROR);
        sockaddr_in bound{};
        int length = sizeof(bound);
        srt_getsockname(socket_, reinterpret_cast<sockaddr*>(&bound), &length);
        port_ = ntohs(bound.sin_port);
    }
    ~Listener() {
        if (accepted_ != SRT_INVALID_SOCK) {
            srt_close(accepted_);
        }
        srt_close(socket_);
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    [[nodiscard]] std::uint16_t port() const {
        return port_;
    }

    /// 接続を 1 つ受け付ける（接続が来るまで待つ）。
    bool accept() {
        sockaddr_storage peer{};
        int length = sizeof(peer);
        accepted_ = srt_accept(socket_, reinterpret_cast<sockaddr*>(&peer), &length);
        return accepted_ != SRT_INVALID_SOCK;
    }

    /// 受け付けた接続の stream ID。
    [[nodiscard]] std::string stream_id() const {
        std::string id(512, '\0');
        int length = static_cast<int>(id.size());
        srt_getsockflag(accepted_, SRTO_STREAMID, id.data(), &length);
        id.resize(static_cast<std::size_t>(length));
        return id;
    }

    /// 受け付けた接続から、total バイトが届くまで受け取る。
    std::vector<std::uint8_t> receive(std::size_t total) {
        std::vector<std::uint8_t> received;
        std::vector<char> buffer(1500);
        while (received.size() < total) {
            const int length =
                srt_recvmsg(accepted_, buffer.data(), static_cast<int>(buffer.size()));
            if (length <= 0) {
                break;
            }
            sizes_.push_back(static_cast<std::size_t>(length));
            received.insert(received.end(), buffer.begin(), buffer.begin() + length);
        }
        return received;
    }

    [[nodiscard]] const std::vector<std::size_t>& message_sizes() const {
        return sizes_;
    }

private:
    SRTSOCKET socket_;
    SRTSOCKET accepted_ = SRT_INVALID_SOCK;
    std::uint16_t port_ = 0;
    std::vector<std::size_t> sizes_;
};

class SrtStreamPublisherTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_GE(srt_startup(), 0);
    }
    void TearDown() override {
        srt_cleanup();
    }

    static StreamTarget target_for(std::uint16_t port) {
        StreamTarget target;
        target.host = "127.0.0.1";
        target.port = port;
        target.latency_ms = 120;
        target.stream_id = kStreamId;
        target.passphrase = kPassphrase;
        return target;
    }

    // TS のパケットの形（先頭が 0x47）で、位置ごとに違う値のバイト列を作る。
    static std::vector<std::uint8_t> ts_packets(std::size_t count) {
        std::vector<std::uint8_t> bytes(count * kTsPacket);
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            bytes[i] = i % kTsPacket == 0 ? std::uint8_t{0x47} : static_cast<std::uint8_t>(i * 7);
        }
        return bytes;
    }

    void expect_no_secret_in_logs() const {
        for (const auto& entry : logger_.entries()) {
            EXPECT_EQ(entry.message.find(kPassphrase), std::string::npos) << entry.message;
            EXPECT_EQ(entry.message.find("live/test"), std::string::npos) << entry.message;
        }
    }

    common::FakeLogger logger_;
};

TEST_F(SrtStreamPublisherTest, SendsTsPacketsToAnEncryptedListenerInLiveSizedMessages) {
    Listener listener(kPassphrase);
    auto accepted = std::async(std::launch::async, [&] { return listener.accept(); });
    auto factory = make_srt_stream_publisher_factory(logger_);

    auto publisher = factory->connect(target_for(listener.port()));
    ASSERT_TRUE(publisher.has_value());
    ASSERT_TRUE(accepted.get());
    EXPECT_EQ(listener.stream_id(), kStreamId);

    // 14 パケット（2632 バイト）は、live モードの 1316 バイト（7 パケット）ずつの 2 つで届く。
    const auto packets = ts_packets(14);
    ASSERT_TRUE(publisher.value()->send(packets).has_value());
    EXPECT_EQ(listener.receive(packets.size()), packets);
    EXPECT_EQ(listener.message_sizes(), (std::vector<std::size_t>{1316, 1316}));
    expect_no_secret_in_logs();
}

TEST_F(SrtStreamPublisherTest, ConnectsWithAes256Keys) {
    Listener listener(kPassphrase, 32);
    auto accepted = std::async(std::launch::async, [&] { return listener.accept(); });
    auto factory = make_srt_stream_publisher_factory(logger_);
    auto target = target_for(listener.port());
    target.key_length = StreamKeyLength::kAes256;

    auto publisher = factory->connect(target);
    ASSERT_TRUE(publisher.has_value());
    ASSERT_TRUE(accepted.get());
    const auto packets = ts_packets(3);
    ASSERT_TRUE(publisher.value()->send(packets).has_value());
    EXPECT_EQ(listener.receive(packets.size()), packets);
}

TEST_F(SrtStreamPublisherTest, ReportsRejectedWhenThePassphraseDiffers) {
    Listener listener("another-passphrase");
    auto factory = make_srt_stream_publisher_factory(logger_);

    auto publisher = factory->connect(target_for(listener.port()));
    ASSERT_FALSE(publisher.has_value());
    EXPECT_EQ(publisher.error(), StreamFailure::kRejected);
    expect_no_secret_in_logs();
}

TEST_F(SrtStreamPublisherTest, RefusesAListenerWithoutEncryption) {
    Listener listener("");
    auto factory = make_srt_stream_publisher_factory(logger_);

    auto publisher = factory->connect(target_for(listener.port()));
    ASSERT_FALSE(publisher.has_value());
    EXPECT_EQ(publisher.error(), StreamFailure::kRejected);
}

TEST_F(SrtStreamPublisherTest, ReportsConnectFailedWhenNobodyListens) {
    std::uint16_t unused_port = 0;
    {
        // 待ち受けを閉じたポートには、もう誰もいない。
        Listener listener(kPassphrase);
        unused_port = listener.port();
    }
    auto factory = make_srt_stream_publisher_factory(logger_);

    auto publisher = factory->connect(target_for(unused_port));
    ASSERT_FALSE(publisher.has_value());
    EXPECT_EQ(publisher.error(), StreamFailure::kConnectFailed);
}

TEST_F(SrtStreamPublisherTest, ReportsResolveFailedForAnUnknownHost) {
    auto factory = make_srt_stream_publisher_factory(logger_);
    auto target = target_for(9000);
    // .invalid は名前解決が必ず失敗する予約済みのドメイン（RFC 2606）。
    target.host = "vocroz-test.invalid";

    auto publisher = factory->connect(target);
    ASSERT_FALSE(publisher.has_value());
    EXPECT_EQ(publisher.error(), StreamFailure::kResolveFailed);
}

TEST_F(SrtStreamPublisherTest, ReportsConnectionFailedAfterTheListenerCloses) {
    auto listener = std::make_unique<Listener>(kPassphrase);
    auto accepted = std::async(std::launch::async, [&] { return listener->accept(); });
    auto factory = make_srt_stream_publisher_factory(logger_);
    auto publisher = factory->connect(target_for(listener->port()));
    ASSERT_TRUE(publisher.has_value());
    ASSERT_TRUE(accepted.get());

    listener.reset();
    // 切断が caller に伝わるまで送り続ける。libsrt は相手の終了の知らせか、相手から何も届かない
    // 時間の上限（既定 5 秒）で接続を閉じるので、10 秒まで待つ。
    const auto packets = ts_packets(7);
    bool failed = false;
    for (int i = 0; i < 1000 && !failed; ++i) {
        const auto sent = publisher.value()->send(packets);
        if (!sent.has_value() && sent.error() == video::VideoIoError::kConnectionFailed) {
            failed = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_TRUE(failed);
}

}  // namespace
}  // namespace vocroz::video_io
