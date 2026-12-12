// SPDX-License-Identifier: AGPL-3.0-only
//
// IdlePeer の実装。

#include "vocroz/test_harness/idle_peer.h"

#include <chrono>
#include <cstdlib>
#include <utility>

#include "vocroz/test_harness/simulated_datagram_socket.h"
#include "vocroz/transport/constants.h"
#include "vocroz/transport/control_lane.h"
#include "vocroz/transport/packet_header.h"
#include "vocroz/transport/ports/control_message_listener.h"
#include "vocroz/transport/reliable_control_channel.h"
#include "vocroz/transport/secure_control_packet_sink.h"

namespace vocroz::test_harness {
namespace {

// 応答が届かないときに、鍵交換の 1 つ目を送り直す間隔（SimulatedClient と同じ）。
constexpr std::chrono::milliseconds kHandshakeRetryInterval{200};

transport::StaticKeyPair generate_keys() {
    auto keys = transport::StaticKeyPair::generate();
    if (!keys) {
        // 鍵を作れない環境では結合テストを続けられない。
        std::abort();
    }
    return std::move(keys).value();
}

// 親機からの制御メッセージは読まない（申請をしないので、届くものもない）。
class IgnoringListener final : public transport::ControlMessageListener {
public:
    void on_control_message(transport::ControlLane /*lane*/,
                            std::span<const std::uint8_t> /*message*/) override {}
};

}  // namespace

// 確立した暗号化セッション。信頼制御層は送るものがなくてもキープアライブを送り続ける。
struct IdlePeer::Link {
    Link(IdlePeer& owner, transport::SecureChannel secure)
        : channel(std::move(secure)),
          socket(owner.network_, owner.address_, owner.host_),
          sink(channel.sealer, socket),
          control(owner.clock_, sink, listener),
          plaintext(transport::kMaxPacketBytes) {}

    transport::SecureChannel channel;
    SimulatedDatagramSocket socket;
    transport::SecureControlPacketSink sink;
    IgnoringListener listener;
    transport::ReliableControlChannel control;
    std::vector<std::uint8_t> plaintext;
};

IdlePeer::IdlePeer(const common::Clock& clock, netsim::SimulatedNetwork& network,
                   const netsim::NodeAddress& address, const netsim::NodeAddress& host,
                   const transport::PublicKey& host_public_key)
    : clock_(clock), network_(network), address_(address), host_(host), keys_(generate_keys()) {
    const auto connection_id = transport::generate_connection_id();
    if (!connection_id) {
        std::abort();
    }
    auto initiator = transport::NoiseIkHandshake::create_initiator(keys_, host_public_key,
                                                                   connection_id.value());
    if (!initiator) {
        std::abort();
    }
    initiation_.assign(transport::kMaxPacketBytes, 0);
    const auto written = initiator.value().write_initiation({}, initiation_);
    if (!written) {
        std::abort();
    }
    initiation_.resize(written.value());
    handshake_ = std::move(initiator).value();
    next_initiation_ = clock_.now();
    network_.attach(address_,
                    [this](const netsim::NodeAddress& /*from*/,
                           std::span<const std::uint8_t> datagram) { on_datagram(datagram); });
}

IdlePeer::~IdlePeer() {
    network_.detach(address_);
}

void IdlePeer::step() {
    if (handshake_ && clock_.now() >= next_initiation_) {
        network_.send(address_, host_, initiation_);
        next_initiation_ = clock_.now() + kHandshakeRetryInterval;
    }
    if (link_) {
        link_->control.tick();
    }
}

void IdlePeer::on_datagram(std::span<const std::uint8_t> datagram) {
    const auto header = transport::parse_packet_header(datagram);
    if (!header) {
        return;
    }
    if (header.value().type == transport::PacketType::kHandshakeResponse) {
        if (!handshake_) {
            return;
        }
        std::vector<std::uint8_t> payload(datagram.size());
        if (!handshake_->read_response(datagram, payload)) {
            return;
        }
        auto secure = handshake_->finish();
        handshake_.reset();
        if (secure) {
            link_ = std::make_unique<Link>(*this, std::move(secure).value());
        }
        return;
    }
    if (!link_) {
        return;
    }
    const auto opened = link_->channel.opener.open(datagram, link_->plaintext);
    if (opened && opened.value().type == transport::PacketType::kControl) {
        static_cast<void>(link_->control.on_control_packet(opened.value().plaintext));
    }
}

}  // namespace vocroz::test_harness
