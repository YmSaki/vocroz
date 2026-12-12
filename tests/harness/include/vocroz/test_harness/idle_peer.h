// SPDX-License-Identifier: AGPL-3.0-only
//
// 結合テストの、申請を送らない接続（悪意のある接続の模型）。
// 親機の静的公開鍵を知る者が、鍵交換だけを済ませ、参加の申請も再接続の申請も送らないまま、
// 信頼制御層のキープアライブだけを送り続ける。親機の接続の枠を占め続けようとする攻撃を再現し、
// 親機がそれを閉じても正規の子機が参加できることを確かめるのに使う（Issue #187、
// docs/adr/0055-unrequested-peer-limits.md）。
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/netsim/simulated_network.h"
#include "vocroz/transport/noise_ik_handshake.h"
#include "vocroz/transport/static_key_pair.h"

namespace vocroz::test_harness {

/// 申請を送らずキープアライブだけを続ける接続。
/// スレッド安全性: 1 つのスレッドから使う。
class IdlePeer {
public:
    /// 作った時点で鍵交換を始める。
    /// @param clock           時刻の取得元。このオブジェクトより長く生存させる
    /// @param network         ネットワーク。このオブジェクトより長く生存させる
    /// @param address         この接続のアドレス
    /// @param host            親機のアドレス
    /// @param host_public_key 親機の静的公開鍵
    IdlePeer(const common::Clock& clock, netsim::SimulatedNetwork& network,
             const netsim::NodeAddress& address, const netsim::NodeAddress& host,
             const transport::PublicKey& host_public_key);
    IdlePeer(const IdlePeer&) = delete;
    IdlePeer& operator=(const IdlePeer&) = delete;
    IdlePeer(IdlePeer&&) = delete;
    IdlePeer& operator=(IdlePeer&&) = delete;
    ~IdlePeer();

    /// 時間を進めたあとの処理（鍵交換の再送、キープアライブ）。ネットワークの配送のあとに呼ぶ。
    void step();

    /// 鍵交換が成り立ったら true。
    [[nodiscard]] bool established() const noexcept {
        return link_ != nullptr;
    }

private:
    struct Link;

    void on_datagram(std::span<const std::uint8_t> datagram);

    const common::Clock& clock_;
    netsim::SimulatedNetwork& network_;
    netsim::NodeAddress address_;
    netsim::NodeAddress host_;
    transport::StaticKeyPair keys_;
    std::optional<transport::NoiseIkHandshake> handshake_;
    std::vector<std::uint8_t> initiation_;
    common::Clock::TimePoint next_initiation_{};
    std::unique_ptr<Link> link_;
};

}  // namespace vocroz::test_harness
