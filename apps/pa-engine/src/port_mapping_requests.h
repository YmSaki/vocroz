// SPDX-License-Identifier: AGPL-3.0-only
//
// 自動ポート開放の依頼先（docs/adr/0028-engine-assembly.md）。
// network の PortMapper はゲートウェイの応答を待ってブロックするので、HostPortMapping は
// コントロールスレッドから直接呼ばず、この依頼先に積むだけにする。本物は PortMappingWorker で、
// テストでは依頼を記録するだけのフェイクに差し替え、結果を決めた順に返す。
#pragma once

#include <chrono>
#include <cstdint>

#include "vocroz/common/result.h"
#include "vocroz/network/network_error.h"
#include "vocroz/network/ports/port_mapper.h"

namespace vocroz::engine {

/// ポート開放の結果。
using PortMappingResult = common::Result<network::PortMapping, network::NetworkError>;

/// ポートの割り当てと解除を、呼び出し元を止めずに依頼する。
/// 依頼は積んだ順に実行する（割り当ての後に積んだ解除は、割り当てが済んでから実行する）。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class PortMappingRequests {
public:
    virtual ~PortMappingRequests() = default;

    /// 割り当て（割り当て済みなら更新）を依頼する。結果は generation を添えて、依頼先が決めた
    /// 経路でコントロールスレッドに届く。
    /// @param internal_port 転送先のローカルのポート
    /// @param lifetime      希望する寿命
    /// @param generation    結果を依頼と結び付ける番号。古い依頼の結果を捨てるために使う
    virtual void request_map(std::uint16_t internal_port, std::chrono::seconds lifetime,
                             std::uint64_t generation) = 0;

    /// 割り当てた転送の解除を依頼する。結果は届かない。
    virtual void request_unmap() = 0;
};

}  // namespace vocroz::engine
