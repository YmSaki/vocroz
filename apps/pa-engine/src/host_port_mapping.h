// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機の自動ポート開放の始まり、更新、終わりを決める
// （docs/adr/0021-udp-socket-and-nat-traversal.md、docs/adr/0028-engine-assembly.md）。
// セッションを作ったら子機との UDP のポートの転送を依頼し、得た外部アドレスを AddressListener で
// 知らせる（HostRendezvousDriver が候補の先頭に入れる）。寿命の半分で更新し、セッションの終了と
// エンジンの終了で解除する。開けられなくてもエラーにはせず、ホールパンチだけで続ける。
// ゲートウェイとのやり取りは PortMappingRequests に積むだけで、コントロールスレッドでは待たない。
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/network/udp_address.h"

#include "port_mapping_requests.h"

namespace vocroz::engine {

/// 親機の自動ポート開放。
/// スレッド安全性: すべてのメンバー関数をコントロールスレッドから呼ぶ。
class HostPortMapping {
public:
    /// 外部アドレスが変わったときの通知先。得たら値を、使えなくなったら std::nullopt を渡す。
    using AddressListener = std::function<void(const std::optional<network::UdpAddress>&)>;

    /// 注入する依存。どれもこのオブジェクトより長く生存させる（AGENTS.md 4.3）。
    struct Ports {
        PortMappingRequests& requests;  ///< 割り当てと解除の依頼先
        const common::Clock& clock;
        common::Logger& logger;
    };

    /// @param ports         注入する依存
    /// @param internal_port 転送先のローカルのポート（子機との通信に使う UDP のポート）
    /// @param on_address    外部アドレスの変化の通知先
    HostPortMapping(Ports ports, std::uint16_t internal_port, AddressListener on_address);

    /// 割り当てを依頼する。セッションを作ったときに呼ぶ。動いている間は何もしない。
    void start();

    /// 割り当てをやめ、解除を依頼する。外部アドレスを使っていれば std::nullopt を知らせる。
    /// セッションの終了とエンジンの終了で呼ぶ。動いていなければ何もしない。
    void stop();

    /// 割り当ての結果を渡す。PortMappingRequests の結果をコントロールスレッドへ移して呼ぶ。
    /// stop() の後や、前のセッションの依頼の結果（generation が違う）は捨てる。
    /// @param generation request_map() に渡した番号
    /// @param result     割り当ての結果
    void on_mapped(std::uint64_t generation, const PortMappingResult& result);

    /// 更新の時刻が来ていれば、割り当ての更新を依頼する。コントロールスレッドの周期ごとに呼ぶ。
    void poll();

    /// 動いている（セッションの間）なら true を返す。
    [[nodiscard]] bool active() const noexcept {
        return active_;
    }

    /// 今使っている外部アドレスを返す。なければ std::nullopt。
    [[nodiscard]] const std::optional<network::UdpAddress>& external_address() const noexcept {
        return external_;
    }

private:
    void request_map();
    void set_external(const std::optional<network::UdpAddress>& address);

    Ports ports_;
    std::uint16_t internal_port_;
    AddressListener on_address_;
    bool active_ = false;
    // 依頼と結果を結び付ける番号。start() と stop() で進め、古い結果を捨てる。
    std::uint64_t generation_ = 0;
    // 結果を待っている割り当ての依頼があるなら true。更新を重ねて依頼しないため。
    bool in_flight_ = false;
    // このセッションで割り当てを依頼したなら true。stop() で解除を依頼するかを決める。
    bool requested_ = false;
    // このセッションで一度でも割り当てられたなら true。更新の失敗と最初の失敗を分けるため。
    bool mapped_once_ = false;
    std::optional<network::UdpAddress> external_;
    std::optional<common::Clock::TimePoint> next_refresh_;
};

}  // namespace vocroz::engine
