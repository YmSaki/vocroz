// SPDX-License-Identifier: AGPL-3.0-only
//
// vocroz/control_protocol/state_names.h の実装。

#include "vocroz/control_protocol/state_names.h"

#include "wire/enum_names.h"

namespace vocroz::control_protocol {

std::string_view canonical_name(SessionState state) noexcept {
    return wire::name_of(state);
}

std::string_view canonical_name(OutputDeviceState state) noexcept {
    return wire::name_of(state);
}

std::string_view canonical_name(ClientState state) noexcept {
    return wire::name_of(state);
}

}  // namespace vocroz::control_protocol
