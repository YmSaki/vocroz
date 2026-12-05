// SPDX-License-Identifier: AGPL-3.0-only
//
// HostPortMapping の実装。

#include "host_port_mapping.h"

#include <algorithm>
#include <string>
#include <utility>

#include "engine_constants.h"

namespace vocroz::engine {
namespace {

[[nodiscard]] const char* method_name(network::PortMappingMethod method) noexcept {
    switch (method) {
        case network::PortMappingMethod::kPcp:
            return "PCP";
        case network::PortMappingMethod::kNatPmp:
            return "NAT-PMP";
        case network::PortMappingMethod::kUpnpIgd:
            return "UPnP-IGD";
    }
    return "?";
}

// 寿命の半分で更新する（docs/adr/0021-udp-socket-and-nat-traversal.md）。寿命が 0（無期限）なら
// 更新しない。
[[nodiscard]] std::optional<std::chrono::seconds> refresh_interval(
    std::chrono::seconds lifetime) noexcept {
    if (lifetime.count() <= 0) {
        return std::nullopt;
    }
    return std::max(lifetime / 2, kMinPortMappingRefreshInterval);
}

}  // namespace

HostPortMapping::HostPortMapping(Ports ports, std::uint16_t internal_port,
                                 AddressListener on_address)
    : ports_(ports), internal_port_(internal_port), on_address_(std::move(on_address)) {}

void HostPortMapping::start() {
    if (active_) {
        return;
    }
    active_ = true;
    mapped_once_ = false;
    ++generation_;
    request_map();
}

void HostPortMapping::stop() {
    if (!active_) {
        return;
    }
    active_ = false;
    // 待っている結果は、届いても捨てる。解除は割り当ての後に積むので、割り当ての途中でも
    // 依頼先が割り当てを済ませてから解除する。
    ++generation_;
    in_flight_ = false;
    next_refresh_.reset();
    if (requested_) {
        requested_ = false;
        ports_.requests.request_unmap();
    }
    set_external(std::nullopt);
}

void HostPortMapping::on_mapped(std::uint64_t generation, const PortMappingResult& result) {
    if (!active_ || generation != generation_) {
        return;
    }
    in_flight_ = false;
    const auto now = ports_.clock.now();
    if (result) {
        const bool first = !mapped_once_;
        mapped_once_ = true;
        set_external(result.value().external);
        if (first) {
            // 外部アドレスは個人を特定しうるので、ログには方法だけを残す（AGENTS.md 6.4）。
            ports_.logger.log(common::LogLevel::kInfo,
                              std::string{"ルーターのポートを開けました（"} +
                                  method_name(result.value().method) + "）");
        }
        const auto interval = refresh_interval(result.value().lifetime);
        next_refresh_ = interval ? std::optional{now + *interval} : std::nullopt;
        return;
    }
    if (mapped_once_) {
        // 更新に失敗した。ルーターの再起動などで外部アドレスが変わったかもしれないので、
        // 届かないかもしれない候補は外し、ホールパンチに任せる。次の更新の時刻にもう一度試す。
        if (external_) {
            ports_.logger.log(common::LogLevel::kWarning,
                              "ルーターのポート開放を更新できません。ホールパンチだけで続けます");
        }
        set_external(std::nullopt);
        next_refresh_ = now + *refresh_interval(kPortMappingLifetime);
        return;
    }
    // 最初の割り当てに失敗した。ポート開放に対応しないルーターでは何度試しても同じなので、
    // このセッションでは試し直さず、ホールパンチだけで続ける。
    ports_.logger.log(common::LogLevel::kInfo,
                      "ルーターのポートを自動で開けられません。ホールパンチだけで続けます");
}

void HostPortMapping::poll() {
    if (!active_ || in_flight_ || !next_refresh_ || ports_.clock.now() < *next_refresh_) {
        return;
    }
    next_refresh_.reset();
    request_map();
}

void HostPortMapping::request_map() {
    in_flight_ = true;
    requested_ = true;
    ports_.requests.request_map(internal_port_, kPortMappingLifetime, generation_);
}

void HostPortMapping::set_external(const std::optional<network::UdpAddress>& address) {
    if (external_ == address) {
        return;
    }
    external_ = address;
    on_address_(external_);
}

}  // namespace vocroz::engine
