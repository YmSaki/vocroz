// SPDX-License-Identifier: AGPL-3.0-only
//
// composition_root.h の実装。

#include "composition_root.h"

#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "vocroz/device/factories.h"
#include "vocroz/ipc/factories.h"
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
#include "vocroz/media/factories.h"
#endif
#include "vocroz/network/factories.h"
#include "vocroz/network/rendezvous_url.h"
#include "vocroz/persistence/crash_dump_handler.h"
#include "vocroz/persistence/factories.h"
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/factories.h"
#endif
#include "vocroz/session/entity_ids.h"
#include "vocroz/session/static_key_loader.h"
#include "vocroz/update/session_lock.h"
#include "vocroz/video/audio_feed_writer.h"

#include "engine_config.h"
#include "engine_constants.h"
#include "stderr_logger.h"
#include "utf8_path.h"
#include "video_recording_files.h"
#include "win/console_stop_signal.h"
#include "win/known_paths.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;

[[nodiscard]] audio_core::MixerConfig mixer_config() {
    audio_core::MixerConfig config;
    config.fader_capacity = kMixerFaderCapacity;
    config.meter_capacity = kMixerMeterCapacity;
    return config;
}

[[nodiscard]] std::string to_utf8(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return {u8.begin(), u8.end()};
}

[[nodiscard]] std::wstring widen_ascii(const std::string& text) {
    // 名前付きミューテックスの名前は 16 進数と英字だけ（session_lock_name()）なので、
    // 1 バイトずつ広げればよい。
    return {text.begin(), text.end()};
}

// パイプの名前（\\.\pipe\vocroz-engine-<SID>-<ハッシュ>）の最後の要素を、単一起動の印の名前に使う。
// パイプと同じ「ユーザー × データフォルダ」の範囲になり、規則を 2 か所に持たずに済む。
[[nodiscard]] std::wstring instance_lock_name(const std::wstring& pipe_name) {
    const auto slash = pipe_name.find_last_of(L'\\');
    return L"Local\\" + pipe_name.substr(slash == std::wstring::npos ? 0 : slash + 1);
}

// 録音のトラックのファイルを開く。JUCE を使わないビルドでは書き出せないので、開けないことにする
// （録音を始めると IO_ERROR で知らせる）。
[[nodiscard]] EngineRecorder::WriterFactory make_writer_factory() {
    return [](const std::filesystem::path& file, audio_core::AudioFileFormat format,
              std::size_t channels) -> common::Result<std::unique_ptr<audio_core::AudioFileWriter>,
                                                      audio_core::AudioFileError> {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
        return media::make_audio_file_writer(file, format, channels);
#else
        (void)file;
        (void)format;
        (void)channels;
        return common::make_unexpected(audio_core::AudioFileError::kIoError);
#endif
    };
}

// 再生するファイルを開く。JUCE を使わないビルドでは読めないので、開けないことにする。
[[nodiscard]] EngineMediaPlayer::ReaderFactory make_reader_factory() {
    return [](const std::filesystem::path& file)
               -> common::Result<std::unique_ptr<audio_core::AudioFileReader>,
                                 audio_core::AudioFileError> {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
        return media::make_audio_file_reader(file);
#else
        (void)file;
        return common::make_unexpected(audio_core::AudioFileError::kIoError);
#endif
    };
}

// pa-video に渡す --log-level の値（pa-engine と同じ段階にする）。
[[nodiscard]] std::string_view log_level_argument(common::LogLevel level) {
    switch (level) {
        case common::LogLevel::kError:
            return "error";
        case common::LogLevel::kWarning:
            return "warn";
        case common::LogLevel::kInfo:
            return "info";
        case common::LogLevel::kDebug:
            return "debug";
    }
    return "info";
}

// --data-dir（なければ %LOCALAPPDATA%\VOCROZ）を絶対パスにそろえて作る。
// パイプとミューテックスの名前はパスから作るので、remote-pa と表記が違っても同じ名前になるように。
// 決められないか作れなければ空を返す。
[[nodiscard]] std::filesystem::path resolve_data_dir(const LaunchOptions& options) {
    const auto base = options.data_dir ? std::optional{std::filesystem::path{std::u8string(
                                             options.data_dir->begin(), options.data_dir->end())}}
                                       : win::default_data_dir();
    if (!base) {
        return {};
    }
    std::error_code error;
    auto absolute = std::filesystem::absolute(*base, error);
    if (error || (std::filesystem::create_directories(absolute, error), error)) {
        return {};
    }
    return absolute;
}

[[nodiscard]] std::unique_ptr<common::Logger> make_logger(const std::filesystem::path& data_dir,
                                                          common::LogLevel level) {
    if (data_dir.empty()) {
        // ログファイルの置き場所がないので、起動できない理由だけでも標準エラー出力に残す。
        return std::make_unique<StderrLogger>(level);
    }
    return persistence::make_rotating_file_logger(
        persistence::LogOptions{.directory = persistence::log_directory(data_dir),
                                .base_name = "pa-engine",
                                .min_level = level});
}

}  // namespace

CompositionRoot::CompositionRoot(const LaunchOptions& options)
    : options_(options),
      data_dir_(resolve_data_dir(options)),
      logger_(make_logger(data_dir_, options.log_level)),
      invite_relay_(loop_),
      offline_rendezvous_(loop_),
      // MIDI のタイムスタンプをブロック内の位置に写すため、ミキサーに時計を渡す
      // （docs/adr/0029-midi-and-vsti.md）。
      // 映像と音声の時間軸を合わせるため、サンプルクロックと QPC の組も作らせる
      // （docs/adr/0046-video-architecture.md）。
      mixer_(mixer_config(), clock_, performance_counter_),
      engine_mixer_(mixer_, *logger_),
      midi_inbox_(clock_),
      device_midi_relay_(loop_, engine_mixer_,
                         [this](std::vector<audio_core::MidiDeviceInfo> devices) {
                             if (!session_) {
                                 return;
                             }
                             std::vector<control_protocol::MidiDevice> listed;
                             listed.reserve(devices.size());
                             for (auto& device : devices) {
                                 listed.push_back(control_protocol::MidiDevice{
                                     std::move(device.id), std::move(device.name)});
                             }
                             session_->on_midi_devices_listed(std::move(listed));
                         }),
      engine_midi_inputs_(EngineMidiInputs::Ports{device_midi_relay_, midi_inbox_,
                                                  [this](std::set<std::string, std::less<>> ids) {
                                                      request_midi_selection(std::move(ids));
                                                  }}),
      device_loss_relay_(mixer_, loop_,
                         [this] {
                             logger_->log(common::LogLevel::kWarning,
                                          "出力デバイスが抜かれたため、Master をミュートしました");
                             session_->on_output_device_lost();
                         }),
      peer_relay_(loop_),
      peer_receive_(peer_relay_, clock_),
      router_(peer_receive_),
      idle_timer_(kIdleShutdownTimeout) {
    // ストリップを削除するときは、子機の MIDI の発音中のノートを止めてからキューを手放す。
    engine_mixer_.set_strip_removal_handler(
        [this](const std::string& strip_id) { midi_inbox_.remove_strip(strip_id); });
}

CompositionRoot::~CompositionRoot() {
    shutdown();
}

int CompositionRoot::run() {
    if (const auto failed = start()) {
        // 起動の失敗は異常終了ではないので、次の起動で警告しないよう正常終了の印を書く。
        if (run_record_) {
            run_record_->mark_clean();
        }
        return *failed;
    }
    win::install_console_stop_signal(loop_);
    logger_->log(common::LogLevel::kInfo, "エンジンを起動しました");
    loop_.run(kControlTickInterval, [this] { on_tick(); });
    win::uninstall_console_stop_signal();
    shutdown();
    // 印は後始末を終えてから書く。これより後（破棄の途中）に落ちたときは、記録より新しい
    // クラッシュダンプで異常終了と判定する（previous_exit.h）。
    if (run_record_) {
        run_record_->mark_clean();
    }
    logger_->log(common::LogLevel::kInfo, "エンジンを終了しました");
    return exit_code_;
}

std::optional<int> CompositionRoot::start() {
    if (data_dir_.empty()) {
        logger_->log(common::LogLevel::kError, "データフォルダを決められないか、作れません");
        return kExitFatal;
    }
    const auto crash_dir = persistence::crash_dump_directory(data_dir_);
    persistence::install_minidump_crash_handler(crash_dir, kCrashDumpProcessName, *logger_);

    const auto pipe_name = ipc::engine_pipe_name(data_dir_);
    if (!pipe_name) {
        logger_->log(common::LogLevel::kError, "パイプの名前を決められません");
        return kExitFatal;
    }
    // 単一起動。同じデータフォルダのエンジンが動いていれば、remote-pa はそちらにつなげばよい。
    auto instance = win::Win32NamedMutex::create(instance_lock_name(pipe_name.value()), true);
    if (!instance) {
        logger_->log(common::LogLevel::kInfo, "同じデータフォルダのエンジンがすでに動いています");
        return instance.error() == win::NamedMutexError::kAlreadyExists ? kExitAlreadyRunning
                                                                        : kExitFatal;
    }
    instance_lock_.emplace(std::move(instance).value());
    // 前回の終わり方は、同じデータフォルダのエンジンが自分だけになってから読み、書き換える。
    run_record_.emplace(data_dir_ / kRunRecordFileName, crash_dir, *logger_);
    previous_exit_ = run_record_->begin();
    if (previous_exit_ == PreviousExit::kUnclean) {
        logger_->log(common::LogLevel::kWarning, "前回のエンジンは正常に終了しませんでした");
    }

    // 乱数が使えないと招待トークンと再接続トークンが推測できる値になるので、起動しない。
    if (!CryptoSecureRandom::is_available()) {
        logger_->log(common::LogLevel::kError, "暗号ライブラリを初期化できません");
        return kExitFatal;
    }
    settings_ = persistence::make_json_settings_store(data_dir_, *logger_);
    secrets_ = persistence::make_dpapi_secret_store(data_dir_);
    auto keys = session::load_static_keys(*secrets_, session::StaticKeyOwner::kHost, *logger_);
    if (!keys) {
        logger_->log(common::LogLevel::kError, "親機の鍵を用意できません");
        return kExitFatal;
    }
    host_keys_.emplace(std::move(keys).value());
    create_rendezvous_client();
    if (!create_peer_network()) {
        // 子機を 1 台も受け付けられないエンジンは役に立たないので、起動しない。
        logger_->log(common::LogLevel::kError, "子機との通信に使う UDP のソケットを開けません");
        return kExitFatal;
    }

    auto channel = ipc::make_pipe_server(pipe_name.value(), *logger_);
    if (!channel) {
        logger_->log(common::LogLevel::kError, "UI の待ち受けを始められません");
        return channel.error() == ipc::PipeError::kAlreadyExists ? kExitAlreadyRunning : kExitFatal;
    }
    ui_channel_ = std::move(channel).value();
    device_catalog_ = device::make_wasapi_audio_device_catalog(*logger_);
    outputs_ = std::make_unique<EngineOutputDevices>(
        *device_catalog_,
        [this](std::string_view id) { return device::make_wasapi_audio_output(id, *logger_); },
        mixer_, device_loss_relay_, *logger_);

    external_sockets_ = std::make_unique<NetworkExternalSocketOpener>(
        *network_environment_, [](network::DatagramListener& listener) {
            // 宛先ごとに OS が選ぶポートで開く。子機との接続のソケットとは分け、外部出力を
            // 独自トランスポートの経路から独立させる。
            return network::make_winsock_udp_endpoint(0, listener);
        });
    external_output_ = std::make_unique<ExternalOutputDriver>(
        engine_mixer_, *external_sockets_, network_random_,
        [this](control_protocol::ExternalOutputResult result) {
            // 送信スレッドから呼ばれるので、コントロールスレッドへ移して session に渡す。
            loop_.post([this, result] { session_->on_external_output_test_finished(result); });
        });

    recorder_ = std::make_unique<EngineRecorder>(EngineRecorder::Ports{
        engine_mixer_, disk_io_, make_writer_factory(),
        [](const std::filesystem::path& folder) {
            return create_take_folder(folder, std::chrono::system_clock::now());
        },
        clock_, *logger_});
    media_player_ = std::make_unique<EngineMediaPlayer>(
        EngineMediaPlayer::Ports{engine_mixer_, disk_io_, make_reader_factory(), *logger_});
    disk_io_.start();

    ui_publisher_ = std::make_unique<UiEventPublisher>(*ui_channel_, *logger_);
    create_video_process();
    // 保存した挿入のプラグインは session が start() で読み込みを頼むので、メッセージスレッドを
    // 先に動かしておく。
    start_juce();
    session::HostSession::Config config;
    config.host_public_key = host_keys_->public_key();
    config.invite_base_url = kInviteBaseUrl;
    // ミュージックの場所を取れなければ、データフォルダの中に置く（録音できないよりよい）。
    config.default_media_folder =
        path_utf8(win::default_media_folder().value_or(data_dir_ / L"media"));
    session_ = std::make_unique<session::HostSession>(
        std::move(config),
        session::HostSession::Ports{*ui_publisher_, engine_mixer_, *outputs_, *peer_links_,
                                    *rendezvous_tap_, *settings_, random_, clock_, *logger_,
                                    *peer_links_, *external_output_, *secrets_, *plugin_rack_,
                                    *plugin_scan_control_, *recorder_, *media_player_,
                                    media_library_, video_process_control(), engine_midi_inputs_});
    peer_events_.bind(session_.get());
    const auto on_registered =
        [this](
            const session::InviteToken& token,
            const common::Result<session::RegisteredInvite, control_protocol::ErrorCode>& result) {
            session_->on_invite_registered(token, result);
        };
    invite_relay_.set_registration_handler(on_registered);
    offline_rendezvous_.set_registration_handler(on_registered);
    // 保存した挿入を戻すには、使えるプラグインの一覧が start() の前に要る。スキャンには時間が
    // かかるので、前回のスキャンの記録から作った一覧を渡し、スキャンは start() の後に始める。
    if (plugin_scan_) {
        auto saved = plugin_scan_->load_saved();
        session_->set_available_plugins(std::move(saved.plugins), saved.blocked);
    }
    // 保存した出力デバイスは session が start() で開く。
    session_->start();
    // 前回の異常終了で閉じられなかった録画を、映像のプロセスに直させる
    // （docs/adr/0046-video-architecture.md）。なければ映像のプロセスは起動しない。
    session_->recover_video_recordings(find_interrupted_recordings(session_->media_folder()));
    if (plugin_scan_) {
        plugin_scan_->start();
    }

    // UI の受け付けは、session が初期状態（全ミュート）になってから始める。
    unclean_exit_notice_ = std::make_unique<UncleanExitNotice>(*ui_publisher_, previous_exit_);
    ui_receiver_ = std::make_unique<UiMessageReceiver>(
        loop_,
        [this](const control_protocol::UiToEngineMessage& message) {
            ui_publisher_->note_ui_message_received();
            session_->handle_ui_message(message);
            unclean_exit_notice_->after_ui_message(message);
        },
        *logger_);
    ui_channel_->set_listener(ui_receiver_.get());
    next_session_tick_ = clock_.now();
    next_midi_scan_ = clock_.now();
    return std::nullopt;
}

void CompositionRoot::create_video_process() {
    const auto pipe_name = ipc::video_pipe_name(data_dir_);
    if (!pipe_name) {
        logger_->log(common::LogLevel::kWarning, "映像のプロセスのパイプの名前を決められません");
        return;
    }
    auto link = ipc::make_pipe_server(pipe_name.value(), *logger_);
    if (!link) {
        logger_->log(common::LogLevel::kWarning, "映像のプロセスとのパイプを作れません");
        return;
    }
    // 共有メモリはここで作ってページを確定させ（AudioFeedRing::create()）、オーディオスレッドが
    // 書き始めてからページフォールトの処理を待たないようにする。
    auto memory = win::Win32SharedMemory::create(video::AudioFeedRing::required_bytes());
    if (!memory) {
        logger_->log(common::LogLevel::kWarning,
                     "映像のプロセスへ音声を渡す共有メモリを作れません");
        return;
    }
    auto ring = video::AudioFeedRing::create(memory->memory());
    if (!ring) {
        logger_->log(common::LogLevel::kWarning, "映像のプロセスへ音声を渡すリングを作れません");
        return;
    }
    video_link_ = std::move(link).value();
    video_feed_memory_ = std::move(memory);
    video_feed_ring_ = ring.value();
    // pa-video は pa-engine と同じバージョンのフォルダから起動する（ADR-0013 の side-by-side）。
    const auto executable =
        win::executable_directory().value_or(std::filesystem::path{}) / L"pa-video.exe";
    video_launcher_ = std::make_unique<win::Win32VideoProcessLauncher>(
        executable, data_dir_, log_level_argument(options_.log_level), video_feed_memory_->handle(),
        *logger_);
    video_supervisor_ = std::make_unique<VideoProcessSupervisor>(
        VideoProcessSupervisor::Ports{*video_launcher_, *video_link_, clock_, *logger_,
                                      [](const std::string& media_folder) {
                                          return make_video_recording_target(
                                              media_folder, std::chrono::system_clock::now());
                                      }},
        VideoProcessSupervisor::Listener{
            [this](control_protocol::VideoProcessState state) { on_video_process_state(state); },
            [this] {
                ui_publisher_->publish(control_protocol::Notice{
                    control_protocol::NoticeSeverity::kWarning, "video_process_failed", {}});
            },
            [this](const std::string& source_id, video::SourceStatusEvent event) {
                // ソースの喪失を session に渡し、LOST にして通知を出させる。
                if (session_) {
                    session_->on_video_source_event(source_id, event);
                }
            },
            [this](const video::VideoRecordingReport& report) {
                if (session_) {
                    session_->on_video_recording_report(report);
                }
            },
            [this](const video::VideoRecoveryReport& report) {
                if (session_) {
                    session_->on_video_recovery_report(report);
                }
            },
            [this](const video::VideoStreamReport& report) {
                if (session_) {
                    session_->on_video_stream_report(report);
                }
            }});
    video_link_receiver_ = std::make_unique<VideoLinkReceiver>(
        loop_, [this](std::string_view message) { video_supervisor_->on_link_message(message); },
        *logger_);
    video_link_->set_listener(video_link_receiver_.get());
}

void CompositionRoot::on_video_process_state(control_protocol::VideoProcessState state) {
    using control_protocol::VideoProcessState;
    if (state == VideoProcessState::kStarting && !engine_mixer_.has_video_feed()) {
        // pa-video が読み始める前にタップをつなぐ。読み手が来るまではリングが満ちて捨てるだけで、
        // オーディオスレッドは待たない。
        auto writer =
            std::make_shared<video::AudioFeedWriter>(*video_feed_ring_, video_feed_memory_);
        if (!engine_mixer_.attach_video_feed(session::kMasterEntityId, std::move(writer))) {
            logger_->log(common::LogLevel::kWarning,
                         "映像のプロセスへ音声を渡すストリームタップをつなげません");
        }
    } else if (state == VideoProcessState::kStopped || state == VideoProcessState::kFailed) {
        engine_mixer_.detach_video_feed();
    }
    ui_publisher_->publish(control_protocol::VideoProcessUpdated{state});
    // 録画は映像のプロセスの異常終了で止まるので、状態の変化を session に渡す。STARTING と同じく
    // コマンドの処理の途中からも来るので、ループに積んで処理の後で反映する。
    loop_.post([this, state] {
        if (session_) {
            session_->on_video_process_state(state);
        }
    });
    if (state == VideoProcessState::kStarting) {
        // 起動したばかりの pa-video はどのソースも捕まえていないので、session のソースを PENDING に
        // 戻す（異常終了の前の ACTIVE や LOST を残さない）。この知らせは session のコマンドの
        // 処理の途中（ensure_started()）からも来るので、ループに積んで処理の後で反映する。
        loop_.post([this] {
            if (session_) {
                session_->on_video_process_restarted();
            }
        });
    }
}

session::VideoProcessControl& CompositionRoot::video_process_control() {
    if (video_supervisor_) {
        return *video_supervisor_;
    }
    return disabled_video_process_;
}

void CompositionRoot::create_rendezvous_client() {
    const std::string_view url = kInviteBaseUrl;
    if (url.empty()) {
        logger_->log(common::LogLevel::kWarning,
                     "ランデブーサーバーの URL がないため、セッションを作れません");
        return;
    }
    auto transport = network::make_winhttp_https_transport(url);
    if (!transport) {
        logger_->log(common::LogLevel::kWarning,
                     "ランデブーサーバーとの HTTPS 通信を始められないため、セッションを作れません");
        return;
    }
    https_transport_ = std::move(transport).value();
    https_rendezvous_ =
        std::make_unique<network::HttpsRendezvousClient>(*https_transport_, invite_relay_);
    rendezvous_ = https_rendezvous_.get();
}

bool CompositionRoot::create_peer_network() {
    // ポートは OS に選ばせる。子機はランデブーサーバーから親機の候補を受け取るので、
    // 決まったポートを開けておく必要はない（docs/adr/0021-udp-socket-and-nat-traversal.md）。
    auto endpoint = network::make_winsock_udp_endpoint(0, router_);
    if (!endpoint) {
        return false;
    }
    endpoint_ = std::move(endpoint).value();
    network_environment_ = network::make_win_network_environment();
    // 招待の HTTPS と UDP のランデブーは、同じホストのサーバーを使う（子機と同じ）。
    const auto url = network::parse_rendezvous_url(kInviteBaseUrl);
    rendezvous_driver_ = std::make_unique<HostRendezvousDriver>(
        HostRendezvousDriver::Ports{*endpoint_, router_, *network_environment_, network_random_,
                                    clock_, *logger_},
        url ? url.value().host : std::string{}, kRendezvousUdpPort);
    create_port_mapping();
    rendezvous_tap_ =
        std::make_unique<RendezvousIdTap>(*rendezvous_, [this](const session::RendezvousId& id) {
            rendezvous_driver_->start(id);
            // ランデブーサーバーに登録できないなら外部アドレスを申告する先がないので、
            // ルーターのポートも開けない。
            if (rendezvous_driver_->active()) {
                port_mapping_->start();
            }
        });
    peer_links_ = std::make_unique<HostPeerLinks>(
        HostPeerLinks::Ports{*endpoint_, peer_receive_, engine_mixer_, midi_inbox_,
                             rendezvous_driver_->rendezvous(), peer_events_, *host_keys_, clock_,
                             *logger_, peer_sending_},
        transport::PlayoutConfig{});
    peer_relay_.set_target(peer_links_.get());
    logger_->log(common::LogLevel::kInfo, "子機の受け付けを UDP のポート " +
                                              std::to_string(endpoint_->local_port()) +
                                              " で始めました");
    return true;
}

void CompositionRoot::create_port_mapping() {
    port_mapper_ = network::make_port_mapper(port_mapping_random_);
    port_mapping_worker_ = std::make_unique<PortMappingWorker>(
        *port_mapper_, [this](std::uint64_t generation, PortMappingResult result) {
            // 作業用のスレッドから呼ばれるので、コントロールスレッドへ移して渡す。
            loop_.post([this, generation, result = std::move(result)] {
                port_mapping_->on_mapped(generation, result);
            });
        });
    port_mapping_ = std::make_unique<HostPortMapping>(
        HostPortMapping::Ports{*port_mapping_worker_, clock_, *logger_}, endpoint_->local_port(),
        [this](const std::optional<network::UdpAddress>& mapped) {
            rendezvous_driver_->set_mapped_address(mapped);
        });
    port_mapping_worker_->start();
}

void CompositionRoot::on_tick() {
    engine_mixer_.collect();
    recorder_->collect();
    if (video_supervisor_) {
        video_supervisor_->tick();
        // プレビューは周期ごとに最新の 1 枚だけを送る。
        if (auto preview = video_supervisor_->take_preview()) {
            ui_publisher_->publish(control_protocol::VideoPreview{std::move(*preview)});
        }
    }
    rendezvous_driver_->poll();
    port_mapping_->poll();
    peer_links_->poll();
    const auto now = clock_.now();
    if (now >= next_midi_scan_) {
        next_midi_scan_ = now + kMidiDeviceScanInterval;
        request_midi_refresh();
    }
    if (now >= next_session_tick_) {
        next_session_tick_ = now + kSessionTickInterval;
        session_->tick();
        apply_activity();
    }
    // メーターは UI がつながっていなくても送る。送信の失敗で UI の切断に気付くため
    // （ui_event_publisher.h）。
    ui_publisher_->publish(control_protocol::Meters{engine_mixer_.read_meters()});
    if (now >= next_link_stats_) {
        next_link_stats_ = now + kLinkStatsInterval;
        // 受信しているストリップがなくても空の一覧を送る。UI は届いた一覧で置き換えるので、
        // 子機が抜けたストリップの古い値が残らない。
        ui_publisher_->publish(control_protocol::LinkStats{peer_links_->read_link_stats()});
        // XRUN のログも同じ 1 秒ごとにまとめる。音切れが続いてもログが埋まらないように。
        outputs_->report_xruns();
    }

    if (idle_timer_.should_exit(now, ui_publisher_->is_ui_connected(), session_exists_)) {
        logger_->log(common::LogLevel::kInfo, "セッションも UI もないため、エンジンを終了します");
        loop_.request_stop();
    }
}

void CompositionRoot::apply_activity() {
    const auto activity = activity_for(session_->snapshot().session.state);
    if (session_exists_ && !activity.session_exists) {
        // セッションが終わった。次のセッションは新しいランデブー ID で登録し直す。
        // 開けたルーターのポートは、本番の外で開けたままにしないよう閉じる。
        port_mapping_->stop();
        rendezvous_driver_->stop();
    }
    session_exists_ = activity.session_exists;
    sleep_inhibitor_.set_inhibited(activity.prevent_sleep);
    if (activity.session_exists && !session_lock_) {
        auto lock = win::Win32NamedMutex::create(
            widen_ascii(update::session_lock_name(to_utf8(data_dir_))), false);
        if (lock) {
            session_lock_.emplace(std::move(lock).value());
        } else {
            logger_->log(common::LogLevel::kWarning,
                         "セッション中の印を作れないため、本番中の更新を止められません");
        }
    } else if (!activity.session_exists && session_lock_) {
        session_lock_.reset();
    }
}

void CompositionRoot::request_midi_refresh() {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
    // 一覧の取得もポートの開閉も、JUCE のメッセージスレッドでしかできない。
    juce_thread_.post([this] { device_midi().refresh(); });
#endif
}

void CompositionRoot::request_midi_selection(std::set<std::string, std::less<>> device_ids) {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
    // 経路を適用したらすぐ弾けるよう、次の周期を待たずに開閉する。
    juce_thread_.post([this, ids = std::move(device_ids)]() mutable {
        auto& inputs = device_midi();
        inputs.set_wanted(std::move(ids));
        inputs.refresh();
    });
#else
    static_cast<void>(device_ids);
#endif
}

#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
DeviceMidiInputs& CompositionRoot::device_midi() {
    if (!device_midi_) {
        midi_catalog_ = device::make_juce_midi_device_catalog();
        device_midi_ = std::make_unique<DeviceMidiInputs>(DeviceMidiInputs::Ports{
            *midi_catalog_,
            [this](const audio_core::MidiDeviceInfo& info) {
                return device::make_juce_midi_input(info.id, clock_, *logger_);
            },
            device_midi_relay_, *logger_});
    }
    return *device_midi_;
}
#endif

void CompositionRoot::start_juce() {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
    juce_thread_.start();
    engine_plugin_rack_ = std::make_unique<EnginePluginRack>(EnginePluginRack::Ports{
        [this](EnginePluginRack::Task task) { return juce_thread_.post(std::move(task)); },
        // プラグインは既定でアウトオブプロセス（インスタンスごとの pa-plugin-host）で動かし、
        // 処理中に落ちても止まっても pa-engine の音声を止めない。オペレーターが信頼済みにした
        // プラグインだけを、遅延を足さずにこのプロセスの中で動かす
        // （docs/adr/0063-plugin-out-of-process.md）。ホストは pa-engine.exe と同じフォルダに置く。
        [this](session::PluginExecution execution) -> std::unique_ptr<session::PluginLoader> {
            switch (execution) {
                case session::PluginExecution::kInProcess:
                    return plugin_host::make_vst3_plugin_loader();
                case session::PluginExecution::kIsolated:
                    break;
            }
            const auto host = win::executable_directory().value_or(std::filesystem::path{}) /
                              L"pa-plugin-host.exe";
            return plugin_host::make_isolated_plugin_loader(
                plugin_host::make_host_launcher(host, {"--serve"}), plugin_name_random_);
        },
        // ホストの中のエディターはホストで開き、それ以外はこのプロセスのウィンドウで開く。
        [] {
            return plugin_host::make_isolating_editor_host(
                plugin_host::make_juce_plugin_editor_host());
        },
        [this](const std::string& insert_id, session::PluginLoadTicket ticket,
               EnginePluginRack::LoadResult result) {
            // メッセージスレッドから呼ばれるので、コントロールスレッドへ移して session に渡す。
            loop_.post([this, insert_id, ticket, result = std::move(result)] {
                session_->on_plugin_loaded(insert_id, ticket, result);
            });
        },
        [this](const std::string& insert_id) {
            loop_.post([this, insert_id] { session_->on_plugin_editor_failed(insert_id); });
        },
        [this](std::vector<session::SavedPluginState> states) {
            loop_.post([this, states = std::move(states)]() mutable {
                session_->on_plugin_states_captured(std::move(states));
            });
        },
        *logger_});
    plugin_rack_ = engine_plugin_rack_.get();

    plugin_catalog_store_ = persistence::make_json_plugin_catalog_store(data_dir_, *logger_);
    // スキャン用ヘルパーは pa-engine.exe と同じフォルダに置く。フォルダを決められなくても
    // 起動は続け、ヘルパーを起動できないことをスキャンのスレッドが記録する。
    const auto helper =
        win::executable_directory().value_or(std::filesystem::path{}) / L"pa-plugin-scanner.exe";
    plugin_scanner_ = plugin_host::make_helper_plugin_scanner(helper, win::vst3_directories(),
                                                              plugin_host::kDefaultScanTimeout);
    plugin_scan_ = std::make_unique<PluginScanWorker>(
        *plugin_scanner_, *plugin_catalog_store_,
        PluginScanWorker::Listener{[this] {
                                       // スキャンのスレッドから呼ばれるので、コントロールスレッドへ移して
                                       // session に渡す。
                                       loop_.post([this] { session_->set_plugin_scanning(true); });
                                   },
                                   [this](PluginScanWorker::Catalog catalog) {
                                       loop_.post([this, catalog = std::move(catalog)] {
                                           session_->set_available_plugins(catalog.plugins,
                                                                           catalog.blocked);
                                           session_->set_plugin_scanning(false);
                                       });
                                   }},
        *logger_);
    plugin_scan_control_ = plugin_scan_.get();
#endif
}

void CompositionRoot::stop_juce() {
#if defined(VOCROZ_PA_ENGINE_HAS_JUCE)
    // ポートを閉じ、プラグインを破棄してから JUCE を終える。キューは Panic を求めてから閉じる
    // ので、音は残らない。
    // 挿入のプラグインの状態は、破棄する前にここで取る。ループはもう止まっているので、
    // メッセージスレッドを止めてから、このスレッドで session に渡して保存する。
    std::optional<std::vector<session::SavedPluginState>> states;
    juce_thread_.stop([this, &states] {
        device_midi_.reset();
        midi_catalog_.reset();
        if (engine_plugin_rack_) {
            states = engine_plugin_rack_->capture_all();
            engine_plugin_rack_->destroy_all();
        }
    });
    if (states && session_) {
        session_->on_plugin_states_captured(std::move(*states));
    }
#endif
}

void CompositionRoot::shutdown() {
    // UI の受信を先に止め、ループに積まれた処理が session を呼ばないようにする。
    if (ui_channel_) {
        ui_channel_->set_listener(nullptr);
    }
    // pa-video に終了を求める（終わらなければ強制的に終わらせる）。受信を先に止める。
    if (video_link_) {
        video_link_->set_listener(nullptr);
    }
    if (video_supervisor_) {
        video_supervisor_->stop();
    }
    // スキャンの途中なら、ファイル 1 つのスキャンが済むまで待つ（ヘルパーの制限時間が上限）。
    if (plugin_scan_) {
        plugin_scan_->stop();
    }
    // 外部出力の送信スレッドを止める（宛先のソケットはドライバーと一緒に閉じる）。
    if (external_output_) {
        external_output_->stop();
    }
    if (outputs_) {
        outputs_->close_output();
    }
    // オーディオ出力を閉じた後なら、録音タップに書くスレッドはないので、録音を止めてファイルを
    // 閉じてよい。閉じるのはディスク I/O スレッドが止まる前の最後の周期（disk_io_ の破棄）。
    if (recorder_) {
        recorder_->stop();
    }
    // オーディオ出力を閉じた後なら、グラフのプラグインの処理はもう呼ばれないので破棄できる。
    stop_juce();
    // 返送を作るオーディオ出力を閉じてから、子機への送信スレッドを止める。送信スレッドが使う
    // endpoint_ は、メンバーの破棄で先に閉じるため。
    if (peer_links_) {
        peer_links_->stop_sending();
    }
    // 開けたルーターのポートを閉じる。解除の依頼を送り終えてから作業用のスレッドを止める。
    if (port_mapping_) {
        port_mapping_->stop();
    }
    if (port_mapping_worker_) {
        port_mapping_worker_->stop();
    }
    if (rendezvous_driver_) {
        rendezvous_driver_->stop();
    }
    sleep_inhibitor_.set_inhibited(false);
    session_lock_.reset();
}

}  // namespace vocroz::engine
