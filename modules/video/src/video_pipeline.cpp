// SPDX-License-Identifier: AGPL-3.0-only
//
// video_pipeline.h の実装。

#include "vocroz/video/video_pipeline.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "vocroz/video/constants.h"

namespace vocroz::video {
namespace {

// 合成スレッドが最初の設定をまだ取り込めていないときに、次に起きるまでの間隔（1 秒の分母）。
// コントロールスレッドが設定を書き換えている最中で、すぐに取り込めるようになる。
constexpr std::int64_t kRetryDivisor = 1000;

}  // namespace

/// ソース 1 つの喪失の知らせを、取り込みを始めた番号とともにパイプラインへ渡す。
/// ソースより長く生存する（LiveSource の中で、ソースより先に作り、後に破棄する）。
class VideoPipeline::SourceSlot final : public FrameSourceListener {
public:
    SourceSlot(VideoPipeline& owner, std::string source_id, std::uint64_t incarnation)
        : owner_(owner), source_id_(std::move(source_id)), incarnation_(incarnation) {}

    void on_source_lost(const std::string& /*source_id*/) override {
        owner_.on_slot_lost(source_id_, incarnation_);
    }

private:
    VideoPipeline& owner_;
    std::string source_id_;
    std::uint64_t incarnation_;
};

/// 取り込み中のソース。slot を source より先に宣言し、source が先に破棄されるようにする。
struct VideoPipeline::LiveSource {
    LiveSource(VideoPipeline& owner, const std::string& source_id, std::uint64_t incarnation)
        : slot(owner, source_id, incarnation) {}

    SourceSlot slot;
    std::unique_ptr<FrameSource> source;
};

/// 合成スレッドが読む、不変の設定。
struct VideoPipeline::ComposeConfig {
    std::uint64_t generation = 0;
    VideoCanvas canvas;
    std::optional<VideoScene> program;
    std::vector<std::pair<std::string, std::shared_ptr<LiveSource>>> sources;
    Renderer renderer;
    bool preview_enabled = false;
};

VideoPipeline::VideoPipeline(FrameSourceFactory& factory, Renderer renderer,
                             std::int64_t qpc_frequency)
    : factory_(factory), qpc_frequency_(qpc_frequency), renderer_(std::move(renderer)) {
    publish();
}

VideoPipeline::~VideoPipeline() {
    // ソースの破棄で喪失の知らせが来ても、受け取る側（ミューテックスと溜める場所）がまだあるうちに
    // 破棄する。
    current_.reset();
    {
        const std::lock_guard lock(config_mutex_);
        pending_.reset();
    }
    retired_.clear();
    sources_.clear();
}

void VideoPipeline::apply_state(const VideoProgramState& state) {
    canvas_ = state.canvas;
    program_ = state.program;
    // 静止画はメディアフォルダから読むので、フォルダが変わったら読み直す。
    const bool folder_changed = state.media_folder != media_folder_;
    media_folder_ = state.media_folder;
    std::erase_if(sources_, [&state](const auto& entry) {
        return std::none_of(state.sources.begin(), state.sources.end(),
                            [&entry](const VideoSource& s) { return s.id == entry.first; });
    });
    for (const auto& source : state.sources) {
        auto& entry = sources_[source.id];
        const bool reload = folder_changed && source.kind == VideoSourceKind::kStillImage;
        if (entry.incarnation != 0 && entry.source == source && !reload) {
            // 対象が変わらなければ取り込みを続ける。喪失していても取り込み直さない（ほかの対象へ
            // 暗黙に切り替えない。対象を設定し直したときだけ探し直す）。
            continue;
        }
        entry.source = source;
        entry.lost = false;
        entry.live.reset();
        start_source(entry);
    }
    publish();
}

void VideoPipeline::set_preview_enabled(bool enabled) {
    if (preview_enabled_ == enabled) {
        return;
    }
    preview_enabled_ = enabled;
    if (!enabled) {
        const std::lock_guard lock(preview_mutex_);
        preview_.reset();
    }
    publish();
}

void VideoPipeline::replace_renderer(Renderer renderer) {
    renderer_ = std::move(renderer);
    device_lost_.store(false, std::memory_order_release);
    // 前のデバイスのテクスチャは新しいデバイスで描けないので、取り込みも始め直す。
    for (auto& [id, entry] : sources_) {
        if (entry.lost) {
            continue;
        }
        entry.live.reset();
        start_source(entry);
    }
    publish();
}

std::vector<SourceReport> VideoPipeline::take_source_reports() {
    std::vector<std::pair<std::string, std::uint64_t>> lost;
    {
        const std::lock_guard lock(lost_mutex_);
        lost.swap(lost_);
    }
    for (const auto& [id, incarnation] : lost) {
        const auto it = sources_.find(id);
        // 削除したソースと、対象を変える前の取り込みの知らせは捨てる。
        if (it == sources_.end() || it->second.incarnation != incarnation || it->second.lost) {
            continue;
        }
        it->second.lost = true;
        reports_.push_back(SourceReport{id, SourceStatusEvent::kLost});
    }
    return std::exchange(reports_, {});
}

std::optional<std::vector<std::uint8_t>> VideoPipeline::take_preview() {
    const std::lock_guard lock(preview_mutex_);
    return std::exchange(preview_, std::nullopt);
}

void VideoPipeline::release_retired() {
    const auto adopted = adopted_generation_.load(std::memory_order_acquire);
    std::erase_if(retired_, [adopted](const auto& entry) { return entry.second <= adopted; });
}

PipelineStats VideoPipeline::stats() const noexcept {
    return PipelineStats{composed_.load(std::memory_order_relaxed),
                         skipped_.load(std::memory_order_relaxed),
                         encoder_dropped_.load(std::memory_order_relaxed),
                         failures_.load(std::memory_order_relaxed)};
}

void VideoPipeline::start_source(SourceEntry& entry) {
    entry.incarnation = next_incarnation_++;
    auto live = std::make_shared<LiveSource>(*this, entry.source.id, entry.incarnation);
    auto created = factory_.create(entry.source, media_folder_, live->slot);
    if (created) {
        live->source = std::move(created).value();
        entry.live = std::move(live);
        reports_.push_back(SourceReport{entry.source.id, SourceStatusEvent::kAcquired});
        return;
    }
    switch (created.error()) {
        case VideoIoError::kDeviceLost:
            // デバイスを作り直した後（replace_renderer()）に取り込み直す。状態は知らせない。
            device_lost_.store(true, std::memory_order_release);
            return;
        case VideoIoError::kUnsupported:
            entry.lost = true;
            reports_.push_back(SourceReport{entry.source.id, SourceStatusEvent::kUnsupported});
            return;
        case VideoIoError::kSourceUnavailable:
        case VideoIoError::kBufferFull:
        case VideoIoError::kWriteFailed:
        case VideoIoError::kDiskFull:
        case VideoIoError::kConnectionFailed:
        case VideoIoError::kEncodeFailed:
            // 対象が見つからない、読めない。ほかの対象へは切り替えず LOST にする。
            entry.lost = true;
            reports_.push_back(SourceReport{entry.source.id, SourceStatusEvent::kLost});
            return;
    }
}

void VideoPipeline::publish() {
    auto config = std::make_shared<ComposeConfig>();
    config->generation = ++generation_;
    config->canvas = canvas_;
    config->program = program_;
    config->renderer = renderer_;
    config->preview_enabled = preview_enabled_;
    for (const auto& [id, entry] : sources_) {
        if (entry.live) {
            config->sources.emplace_back(id, entry.live);
        }
    }
    std::shared_ptr<const ComposeConfig> previous;
    {
        const std::lock_guard lock(config_mutex_);
        previous = std::exchange(pending_, std::move(config));
    }
    // 合成スレッドが前の設定をまだ使っているかもしれないので、すぐには破棄しない。
    if (previous) {
        retired_.emplace_back(std::move(previous), generation_);
    }
    release_retired();
}

void VideoPipeline::on_slot_lost(const std::string& source_id, std::uint64_t incarnation) {
    const std::lock_guard lock(lost_mutex_);
    lost_.emplace_back(source_id, incarnation);
}

void VideoPipeline::adopt_config() {
    // コントロールスレッドが書き換えている最中なら待たず、前の設定のまま描く。
    const std::unique_lock lock(config_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || pending_ == current_) {
        return;
    }
    // 前の設定は retired_ が持っているので、ここで参照を外しても合成スレッドでは破棄されない。
    current_ = pending_;
    adopted_generation_.store(current_->generation, std::memory_order_release);
}

std::int64_t VideoPipeline::compose_tick(std::int64_t now_qpc) {
    adopt_config();
    if (!current_) {
        return now_qpc + qpc_frequency_ / kRetryDivisor;
    }
    const ComposeConfig& config = *current_;
    if (!clock_started_ || clock_.fps != config.canvas.fps) {
        // フレームレートを変えたら、今を起点に周期を数え直す。
        clock_ = CompositionClock{now_qpc, qpc_frequency_, config.canvas.fps};
        next_index_ = 0;
        clock_started_ = true;
    }
    const auto tick = FrameDropPolicy::plan_tick(clock_, next_index_, now_qpc);
    if (!tick.compose_index) {
        return clock_.tick_time(next_index_);
    }
    skipped_.fetch_add(tick.skipped, std::memory_order_relaxed);
    next_index_ = tick.next_index;
    const std::int64_t next_wake = clock_.tick_time(next_index_);
    // プレビューの頻度は合成の周期の時刻で数える。起きた時刻の揺れで、ちょうど上限の間隔の周期を
    // 取りこぼさないため。
    const std::int64_t compose_qpc = clock_.tick_time(*tick.compose_index);
    const bool want_preview =
        config.preview_enabled && config.renderer.preview && compose_qpc >= next_preview_qpc_;
    const bool want_encoder = encoder_queue_.is_open();
    if ((!want_preview && !want_encoder) || !config.renderer.compositor || device_lost()) {
        return next_wake;
    }
    compose(config, compose_qpc, want_preview, want_encoder);
    return next_wake;
}

void VideoPipeline::compose(const ComposeConfig& config, std::int64_t compose_qpc,
                            bool want_preview, bool want_encoder) {
    frame_infos_.clear();
    frame_refs_.clear();
    compose_items_.clear();
    for (const auto& [id, live] : config.sources) {
        if (auto frame = live->source->latest_frame()) {
            frame_infos_.push_back(SourceFrameInfo{id, frame->size});
            frame_refs_.push_back(std::move(*frame));
        }
    }
    if (config.program) {
        for (const auto& placement :
             plan_composition(*config.program, config.canvas, frame_infos_)) {
            const auto it = std::find_if(frame_infos_.begin(), frame_infos_.end(),
                                         [&placement](const SourceFrameInfo& info) {
                                             return info.source_id == placement.source_id;
                                         });
            const auto index = static_cast<std::size_t>(std::distance(frame_infos_.begin(), it));
            compose_items_.push_back(ComposeItem{frame_refs_[index], placement.source_rect,
                                                 placement.dest_rect, placement.opacity});
        }
    }
    auto composed = config.renderer.compositor->compose(config.canvas, compose_items_);
    // ソースのフレームを早く返す（Windows Graphics Capture のフレームプールのバッファを空ける）。
    compose_items_.clear();
    frame_refs_.clear();
    if (!composed) {
        if (composed.error() == VideoIoError::kDeviceLost) {
            device_lost_.store(true, std::memory_order_release);
        } else {
            failures_.fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }
    composed_.fetch_add(1, std::memory_order_relaxed);
    if (want_encoder && !encoder_queue_.try_push(ComposedFrame{composed.value(), compose_qpc})) {
        encoder_dropped_.fetch_add(1, std::memory_order_relaxed);
    }
    if (!want_preview) {
        return;
    }
    const std::int64_t period = qpc_frequency_ / kPreviewMaxFps;
    // 遅れていたら今の周期から数え直し、取り戻すために続けて作らない。
    next_preview_qpc_ = next_preview_qpc_ + period > compose_qpc ? next_preview_qpc_ + period
                                                                 : compose_qpc + period;
    auto jpeg =
        config.renderer.preview->encode(composed.value(), kPreviewSize, kMaxPreviewJpegBytes);
    if (!jpeg) {
        if (jpeg.error() == VideoIoError::kDeviceLost) {
            device_lost_.store(true, std::memory_order_release);
        } else {
            failures_.fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }
    // コントロールスレッドが取り出している最中なら待たずに捨てる（次の 1 枚がすぐ来る）。
    const std::unique_lock lock(preview_mutex_, std::try_to_lock);
    if (lock.owns_lock()) {
        preview_ = std::move(jpeg).value();
    }
}

}  // namespace vocroz::video
