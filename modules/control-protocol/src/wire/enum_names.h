// SPDX-License-Identifier: AGPL-3.0-only
//
// 状態とエラーコードの列挙子と、JSON での名前（仕様書の正規名）の対応表。
// 名前の対応はこの表だけに書き、エンコードとデコードの両方がこれを引く（知識を 1
// か所にまとめるため）。
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

#include "vocroz/control_protocol/states.h"

namespace vocroz::control_protocol::wire {

/// 列挙子と名前の組。
template <typename E>
struct EnumName {
    E value;
    std::string_view name;
};

/// 列挙型ごとの対応表。列挙子の宣言順に並べる。
template <typename E>
struct EnumNames;

template <>
struct EnumNames<SessionState> {
    static constexpr std::array<EnumName<SessionState>, 6> kTable{{
        {SessionState::kIdle, "IDLE"},
        {SessionState::kCreating, "CREATING"},
        {SessionState::kReady, "READY"},
        {SessionState::kActive, "ACTIVE"},
        {SessionState::kEnding, "ENDING"},
        {SessionState::kError, "ERROR"},
    }};
};

template <>
struct EnumNames<ConnectionState> {
    static constexpr std::array<EnumName<ConnectionState>, 6> kTable{{
        {ConnectionState::kPending, "PENDING"},
        {ConnectionState::kConnecting, "CONNECTING"},
        {ConnectionState::kConnected, "CONNECTED"},
        {ConnectionState::kReconnecting, "RECONNECTING"},
        {ConnectionState::kLost, "LOST"},
        {ConnectionState::kFailed, "FAILED"},
    }};
};

template <>
struct EnumNames<SignalState> {
    static constexpr std::array<EnumName<SignalState>, 4> kTable{{
        {SignalState::kReceiving, "RECEIVING"},
        {SignalState::kPaused, "PAUSED"},
        {SignalState::kResuming, "RESUMING"},
        {SignalState::kNoSignal, "NO_SIGNAL"},
    }};
};

template <>
struct EnumNames<OutputDeviceState> {
    static constexpr std::array<EnumName<OutputDeviceState>, 3> kTable{{
        {OutputDeviceState::kNone, "NONE"},
        {OutputDeviceState::kOpen, "OPEN"},
        {OutputDeviceState::kLost, "LOST"},
    }};
};

template <>
struct EnumNames<MasterMuteReason> {
    static constexpr std::array<EnumName<MasterMuteReason>, 2> kTable{{
        {MasterMuteReason::kOperator, "OPERATOR"},
        {MasterMuteReason::kSafety, "SAFETY"},
    }};
};

template <>
struct EnumNames<ClientState> {
    static constexpr std::array<EnumName<ClientState>, 8> kTable{{
        {ClientState::kDisconnected, "DISCONNECTED"},
        {ClientState::kResolving, "RESOLVING"},
        {ClientState::kAuthenticating, "AUTHENTICATING"},
        {ClientState::kWaitingApproval, "WAITING_APPROVAL"},
        {ClientState::kConnecting, "CONNECTING"},
        {ClientState::kConnected, "CONNECTED"},
        {ClientState::kReconnecting, "RECONNECTING"},
        {ClientState::kFailed, "FAILED"},
    }};
};

template <>
struct EnumNames<ErrorCode> {
    static constexpr std::array<EnumName<ErrorCode>, 14> kTable{{
        {ErrorCode::kRejected, "REJECTED"},
        {ErrorCode::kInviteExpired, "INVITE_EXPIRED"},
        {ErrorCode::kInviteRevoked, "INVITE_REVOKED"},
        {ErrorCode::kInviteInvalid, "INVITE_INVALID"},
        {ErrorCode::kUnreachable, "UNREACHABLE"},
        {ErrorCode::kReconnectTimeout, "RECONNECT_TIMEOUT"},
        {ErrorCode::kSessionEnded, "SESSION_ENDED"},
        {ErrorCode::kRevisionConflict, "REVISION_CONFLICT"},
        {ErrorCode::kNotFound, "NOT_FOUND"},
        {ErrorCode::kInvalidState, "INVALID_STATE"},
        {ErrorCode::kEngineError, "ENGINE_ERROR"},
        {ErrorCode::kDeviceUnavailable, "DEVICE_UNAVAILABLE"},
        {ErrorCode::kInviteUnverifiable, "INVITE_UNVERIFIABLE"},
        {ErrorCode::kHostKeyMismatch, "HOST_KEY_MISMATCH"},
    }};
};

template <>
struct EnumNames<NoticeSeverity> {
    // 重要度は状態ではないので、UI の慣習に合わせて小文字にする。
    static constexpr std::array<EnumName<NoticeSeverity>, 2> kTable{{
        {NoticeSeverity::kInfo, "info"},
        {NoticeSeverity::kWarning, "warning"},
    }};
};

template <>
struct EnumNames<BusKind> {
    static constexpr std::array<EnumName<BusKind>, 2> kTable{{
        {BusKind::kUser, "USER"},
        {BusKind::kCue, "CUE"},
    }};
};

template <>
struct EnumNames<SendTap> {
    static constexpr std::array<EnumName<SendTap>, 2> kTable{{
        {SendTap::kPostFader, "POST_FADER"},
        {SendTap::kPreFader, "PRE_FADER"},
    }};
};

template <>
struct EnumNames<RoutingIssue> {
    static constexpr std::array<EnumName<RoutingIssue>, 13> kTable{{
        {RoutingIssue::kInvalidId, "INVALID_ID"},
        {RoutingIssue::kDuplicateId, "DUPLICATE_ID"},
        {RoutingIssue::kTooManyItems, "TOO_MANY_ITEMS"},
        {RoutingIssue::kUnknownNode, "UNKNOWN_NODE"},
        {RoutingIssue::kInvalidSend, "INVALID_SEND"},
        {RoutingIssue::kInvalidSendTap, "INVALID_SEND_TAP"},
        {RoutingIssue::kDelayOutOfRange, "DELAY_OUT_OF_RANGE"},
        {RoutingIssue::kOutputChannelOutOfRange, "OUTPUT_CHANNEL_OUT_OF_RANGE"},
        {RoutingIssue::kOverlappingOutputs, "OVERLAPPING_OUTPUTS"},
        {RoutingIssue::kUndelayedLoop, "UNDELAYED_LOOP"},
        {RoutingIssue::kUnknownPlugin, "UNKNOWN_PLUGIN"},
        {RoutingIssue::kUnsupportedPlugin, "UNSUPPORTED_PLUGIN"},
        {RoutingIssue::kInvalidMidiRoute, "INVALID_MIDI_ROUTE"},
    }};
};

template <>
struct EnumNames<MidiSourceKind> {
    static constexpr std::array<EnumName<MidiSourceKind>, 2> kTable{{
        {MidiSourceKind::kDevice, "DEVICE"},
        {MidiSourceKind::kStrip, "STRIP"},
    }};
};

template <>
struct EnumNames<InputSourceKind> {
    static constexpr std::array<EnumName<InputSourceKind>, 2> kTable{{
        {InputSourceKind::kMicrophone, "MICROPHONE"},
        {InputSourceKind::kApplicationAudio, "APP_AUDIO"},
    }};
};

template <>
struct EnumNames<ExternalOutputState> {
    static constexpr std::array<EnumName<ExternalOutputState>, 3> kTable{{
        {ExternalOutputState::kStopped, "STOPPED"},
        {ExternalOutputState::kRunning, "RUNNING"},
        {ExternalOutputState::kTesting, "TESTING"},
    }};
};

template <>
struct EnumNames<ExternalOutputProfile> {
    static constexpr std::array<EnumName<ExternalOutputProfile>, 2> kTable{{
        {ExternalOutputProfile::kOpusStereo, "OPUS_STEREO"},
        {ExternalOutputProfile::kOpusMono, "OPUS_MONO"},
    }};
};

template <>
struct EnumNames<SrtpSuite> {
    static constexpr std::array<EnumName<SrtpSuite>, 2> kTable{{
        {SrtpSuite::kAesCm128HmacSha1_80, "AES_CM_128_HMAC_SHA1_80"},
        {SrtpSuite::kAesCm128HmacSha1_32, "AES_CM_128_HMAC_SHA1_32"},
    }};
};

template <>
struct EnumNames<ExternalOutputResult> {
    static constexpr std::array<EnumName<ExternalOutputResult>, 3> kTable{{
        {ExternalOutputResult::kOk, "OK"},
        {ExternalOutputResult::kResolveFailed, "RESOLVE_FAILED"},
        {ExternalOutputResult::kSendFailed, "SEND_FAILED"},
    }};
};

template <>
struct EnumNames<BlockedPluginReason> {
    static constexpr std::array<EnumName<BlockedPluginReason>, 3> kTable{{
        {BlockedPluginReason::kCrashed, "CRASHED"},
        {BlockedPluginReason::kTimedOut, "TIMED_OUT"},
        {BlockedPluginReason::kInvalidOutput, "INVALID_OUTPUT"},
    }};
};

template <>
struct EnumNames<RecordingFormat> {
    static constexpr std::array<EnumName<RecordingFormat>, 2> kTable{{
        {RecordingFormat::kWav, "WAV"},
        {RecordingFormat::kFlac, "FLAC"},
    }};
};

template <>
struct EnumNames<PluginInsertState> {
    static constexpr std::array<EnumName<PluginInsertState>, 3> kTable{{
        {PluginInsertState::kLoading, "LOADING"},
        {PluginInsertState::kReady, "READY"},
        {PluginInsertState::kFailed, "FAILED"},
    }};
};

template <>
struct EnumNames<RecorderState> {
    static constexpr std::array<EnumName<RecorderState>, 2> kTable{{
        {RecorderState::kStopped, "STOPPED"},
        {RecorderState::kRecording, "RECORDING"},
    }};
};

template <>
struct EnumNames<VideoProcessState> {
    static constexpr std::array<EnumName<VideoProcessState>, 4> kTable{{
        {VideoProcessState::kStopped, "STOPPED"},
        {VideoProcessState::kStarting, "STARTING"},
        {VideoProcessState::kRunning, "RUNNING"},
        {VideoProcessState::kFailed, "FAILED"},
    }};
};

template <>
struct EnumNames<VideoRecorderState> {
    static constexpr std::array<EnumName<VideoRecorderState>, 2> kTable{{
        {VideoRecorderState::kStopped, "STOPPED"},
        {VideoRecorderState::kRecording, "RECORDING"},
    }};
};

template <>
struct EnumNames<VideoRecorderResult> {
    static constexpr std::array<EnumName<VideoRecorderResult>, 9> kTable{{
        {VideoRecorderResult::kOk, "OK"},
        {VideoRecorderResult::kDiskFull, "DISK_FULL"},
        {VideoRecorderResult::kWriteFailed, "WRITE_FAILED"},
        {VideoRecorderResult::kWriteStalled, "WRITE_STALLED"},
        {VideoRecorderResult::kEncoderUnavailable, "ENCODER_UNAVAILABLE"},
        {VideoRecorderResult::kEncodeFailed, "ENCODE_FAILED"},
        {VideoRecorderResult::kDeviceLost, "DEVICE_LOST"},
        {VideoRecorderResult::kFolderUnavailable, "FOLDER_UNAVAILABLE"},
        {VideoRecorderResult::kProcessFailed, "PROCESS_FAILED"},
    }};
};

template <>
struct EnumNames<VideoOutputState> {
    static constexpr std::array<EnumName<VideoOutputState>, 4> kTable{{
        {VideoOutputState::kStopped, "STOPPED"},
        {VideoOutputState::kConnecting, "CONNECTING"},
        {VideoOutputState::kRunning, "RUNNING"},
        {VideoOutputState::kTesting, "TESTING"},
    }};
};

template <>
struct EnumNames<VideoOutputKeyLength> {
    static constexpr std::array<EnumName<VideoOutputKeyLength>, 2> kTable{{
        {VideoOutputKeyLength::kAes128, "AES_128"},
        {VideoOutputKeyLength::kAes256, "AES_256"},
    }};
};

template <>
struct EnumNames<VideoOutputResult> {
    static constexpr std::array<EnumName<VideoOutputResult>, 9> kTable{{
        {VideoOutputResult::kOk, "OK"},
        {VideoOutputResult::kResolveFailed, "RESOLVE_FAILED"},
        {VideoOutputResult::kConnectFailed, "CONNECT_FAILED"},
        {VideoOutputResult::kRejected, "REJECTED"},
        {VideoOutputResult::kConnectionLost, "CONNECTION_LOST"},
        {VideoOutputResult::kEncoderUnavailable, "ENCODER_UNAVAILABLE"},
        {VideoOutputResult::kEncodeFailed, "ENCODE_FAILED"},
        {VideoOutputResult::kDeviceLost, "DEVICE_LOST"},
        {VideoOutputResult::kProcessFailed, "PROCESS_FAILED"},
    }};
};

template <>
struct EnumNames<PluginInsertFailure> {
    static constexpr std::array<EnumName<PluginInsertFailure>, 6> kTable{{
        {PluginInsertFailure::kNotFound, "NOT_FOUND"},
        {PluginInsertFailure::kInstantiateFailed, "INSTANTIATE_FAILED"},
        {PluginInsertFailure::kUnsupportedLayout, "UNSUPPORTED_LAYOUT"},
        {PluginInsertFailure::kProcessingFailed, "PROCESSING_FAILED"},
        {PluginInsertFailure::kHostLost, "HOST_LOST"},
        {PluginInsertFailure::kNotResponding, "NOT_RESPONDING"},
    }};
};

template <>
struct EnumNames<RecorderResult> {
    static constexpr std::array<EnumName<RecorderResult>, 4> kTable{{
        {RecorderResult::kOk, "OK"},
        {RecorderResult::kDiskFull, "DISK_FULL"},
        {RecorderResult::kIoError, "IO_ERROR"},
        {RecorderResult::kFolderUnavailable, "FOLDER_UNAVAILABLE"},
    }};
};

template <>
struct EnumNames<MediaTransport> {
    static constexpr std::array<EnumName<MediaTransport>, 3> kTable{{
        {MediaTransport::kStopped, "STOPPED"},
        {MediaTransport::kPlaying, "PLAYING"},
        {MediaTransport::kPaused, "PAUSED"},
    }};
};

template <>
struct EnumNames<MediaResult> {
    static constexpr std::array<EnumName<MediaResult>, 4> kTable{{
        {MediaResult::kOk, "OK"},
        {MediaResult::kNotFound, "NOT_FOUND"},
        {MediaResult::kUnsupportedFormat, "UNSUPPORTED_FORMAT"},
        {MediaResult::kIoError, "IO_ERROR"},
    }};
};

template <>
struct EnumNames<VideoSourceKind> {
    static constexpr std::array<EnumName<VideoSourceKind>, 3> kTable{{
        {VideoSourceKind::kStillImage, "STILL_IMAGE"},
        {VideoSourceKind::kWindow, "WINDOW"},
        {VideoSourceKind::kDisplay, "DISPLAY"},
    }};
};

template <>
struct EnumNames<UpdateState> {
    static constexpr std::array<EnumName<UpdateState>, 3> kTable{{
        {UpdateState::kIdle, "IDLE"},
        {UpdateState::kChecking, "CHECKING"},
        {UpdateState::kApplying, "APPLYING"},
    }};
};

template <>
struct EnumNames<VideoSourceStatus> {
    static constexpr std::array<EnumName<VideoSourceStatus>, 4> kTable{{
        {VideoSourceStatus::kPending, "PENDING"},
        {VideoSourceStatus::kActive, "ACTIVE"},
        {VideoSourceStatus::kLost, "LOST"},
        {VideoSourceStatus::kUnsupported, "UNSUPPORTED"},
    }};
};

template <>
struct EnumNames<UpdateCheckResult> {
    static constexpr std::array<EnumName<UpdateCheckResult>, 4> kTable{{
        {UpdateCheckResult::kUpToDate, "UP_TO_DATE"},
        {UpdateCheckResult::kAvailable, "AVAILABLE"},
        {UpdateCheckResult::kRejected, "REJECTED"},
        {UpdateCheckResult::kFailed, "FAILED"},
    }};
};

template <>
struct EnumNames<DiagnosticsState> {
    static constexpr std::array<EnumName<DiagnosticsState>, 2> kTable{{
        {DiagnosticsState::kIdle, "IDLE"},
        {DiagnosticsState::kCreating, "CREATING"},
    }};
};

/// 対応表が列挙子の宣言順（0, 1, 2, ...）に並んでいるかを確かめる。
/// 列挙子を追加したのに表を更新し忘れると、途中の抜けはここで、末尾の抜けは往復のテストで見つかる。
template <typename E>
constexpr bool is_in_declaration_order() {
    const auto& table = EnumNames<E>::kTable;
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (static_cast<std::size_t>(table[i].value) != i) {
            return false;
        }
    }
    return true;
}

static_assert(is_in_declaration_order<SessionState>());
static_assert(is_in_declaration_order<ConnectionState>());
static_assert(is_in_declaration_order<SignalState>());
static_assert(is_in_declaration_order<OutputDeviceState>());
static_assert(is_in_declaration_order<MasterMuteReason>());
static_assert(is_in_declaration_order<ClientState>());
static_assert(is_in_declaration_order<ErrorCode>());
static_assert(is_in_declaration_order<NoticeSeverity>());
static_assert(is_in_declaration_order<BusKind>());
static_assert(is_in_declaration_order<SendTap>());
static_assert(is_in_declaration_order<RoutingIssue>());
static_assert(is_in_declaration_order<InputSourceKind>());
static_assert(is_in_declaration_order<ExternalOutputState>());
static_assert(is_in_declaration_order<ExternalOutputProfile>());
static_assert(is_in_declaration_order<SrtpSuite>());
static_assert(is_in_declaration_order<ExternalOutputResult>());
static_assert(is_in_declaration_order<BlockedPluginReason>());
static_assert(is_in_declaration_order<PluginInsertState>());
static_assert(is_in_declaration_order<PluginInsertFailure>());
static_assert(is_in_declaration_order<RecordingFormat>());
static_assert(is_in_declaration_order<RecorderState>());
static_assert(is_in_declaration_order<RecorderResult>());
static_assert(is_in_declaration_order<MediaTransport>());
static_assert(is_in_declaration_order<MediaResult>());
static_assert(is_in_declaration_order<VideoSourceKind>());
static_assert(is_in_declaration_order<VideoSourceStatus>());
static_assert(is_in_declaration_order<VideoProcessState>());
static_assert(is_in_declaration_order<VideoRecorderState>());
static_assert(is_in_declaration_order<VideoRecorderResult>());
static_assert(is_in_declaration_order<VideoOutputState>());
static_assert(is_in_declaration_order<VideoOutputKeyLength>());
static_assert(is_in_declaration_order<VideoOutputResult>());
static_assert(is_in_declaration_order<UpdateState>());
static_assert(is_in_declaration_order<UpdateCheckResult>());
static_assert(is_in_declaration_order<DiagnosticsState>());

/// 列挙子の JSON での名前を返す。
template <typename E>
[[nodiscard]] constexpr std::string_view name_of(E value) noexcept {
    for (const auto& entry : EnumNames<E>::kTable) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    // 表は宣言順で抜けがないことを static_assert で確かめているので、ここには来ない。
    return {};
}

/// JSON での名前から列挙子を返す。大文字と小文字は区別する。
/// @return 該当する列挙子。未知の名前なら std::nullopt
template <typename E>
[[nodiscard]] constexpr std::optional<E> value_of(std::string_view name) noexcept {
    for (const auto& entry : EnumNames<E>::kTable) {
        if (entry.name == name) {
            return entry.value;
        }
    }
    return std::nullopt;
}

}  // namespace vocroz::control_protocol::wire
