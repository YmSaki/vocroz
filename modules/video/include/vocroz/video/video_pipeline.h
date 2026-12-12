// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の中の映像のパイプライン（docs/adr/0046-video-architecture.md の「GPU 合成」
// 「フレームを捨てる規則」「プレビュー」）。
//
// - コントロールスレッドが、pa-engine から受け取った番組の状態（apply_state()）に合わせて、
//   ソースの取り込みを始め（FrameSourceFactory）、やめる。番組のシーンを切り替えると、次の合成の
//   周期から新しいシーンを描く
// - 合成スレッドが、出力のフレームの間隔ごと（compose_tick()）に、各ソースの最新のフレームを集め、
//   plan_composition() の配置で Compositor に合成させ、エンコーダーの待ち行列とプレビューへ渡す。
//   遅れたら遅れた周期を飛ばし（FrameDropPolicy::plan_tick()）、待ち行列がいっぱいなら捨てる。
//   どちらも数える
// - プレビューは購読されている間だけ、最大 kPreviewMaxFps で kPreviewSize の JPEG にし、最新の
//   1 枚だけを持つ
// - 合成スレッドは、ほかのスレッドを待たない。コントロールスレッドが作った設定（ソース、シーン、
//   合成の部品）は、変わるたびに新しい不変の設定として作り直し、合成スレッドは周期の始めに
//   try_lock で取り込む（取り込めなければ前の設定のまま描く）。ダブルバッファリングと同じ考え方
// - ソースと合成の部品の破棄はコントロールスレッドで行う。合成スレッドが新しい設定に移ったことを
//   確かめるまで、古い設定を取っておく（Windows Graphics Capture のソースはコントロールスレッドで
//   破棄する約束のため）
// - ソースの喪失（FrameSourceListener）は、どのスレッドから届いても溜めておき、コントロール
//   スレッドが take_source_reports() で pa-engine へ送る。取り込みを始めた後に届いた、前の対象の
//   喪失の知らせは捨てる。喪失したソースは、pa-engine が対象を設定し直すまで取り込み直さない
//   （ほかの対象へ暗黙に切り替えない）
// - GPU のデバイスが失われたら（kDeviceLost）合成をやめて device_lost() で知らせる。
//   コンポジションルートが部品を作り直して replace_renderer() を呼ぶと、ソースも作り直す
//
// OS と GPU に依存しないので、Linux の CI でフェイクを使って単体テストする。
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vocroz/video/composed_frame_queue.h"
#include "vocroz/video/composition_plan.h"
#include "vocroz/video/frame_drop_policy.h"
#include "vocroz/video/ports/compositor.h"
#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/ports/frame_source_factory.h"
#include "vocroz/video/ports/preview_encoder.h"
#include "vocroz/video/program_state.h"
#include "vocroz/video/source_status.h"

namespace vocroz::video {

/// パイプラインの観測値（累計）。
struct PipelineStats {
    /// 合成したフレーム。
    std::uint64_t composed = 0;
    /// 合成が遅れて飛ばした周期。
    std::uint64_t skipped = 0;
    /// エンコーダーの待ち行列に入れられずに捨てたフレーム。
    std::uint64_t encoder_dropped = 0;
    /// 合成かプレビューの作成に失敗した回数（デバイスの喪失を除く）。
    std::uint64_t failures = 0;

    friend bool operator==(const PipelineStats&, const PipelineStats&) = default;
};

/// ソースの取り込みの状態の知らせ（pa-engine へ送る）。
struct SourceReport {
    std::string source_id;
    /// kAcquired、kLost、kUnsupported のどれか。
    SourceStatusEvent event = SourceStatusEvent::kLost;

    friend bool operator==(const SourceReport&, const SourceReport&) = default;
};

/// 映像のパイプライン。
/// スレッド安全性: 関数ごとに呼ぶスレッドを書く。構築と破棄はコントロールスレッドで行い、
/// 破棄の前に合成スレッドを止める。
class VideoPipeline {
public:
    /// 合成の部品。GPU のデバイスを作り直したら、まとめて差し替える。
    struct Renderer {
        std::shared_ptr<Compositor> compositor;
        std::shared_ptr<PreviewEncoder> preview;
    };

    /// @param factory       ソースの取り込みの開始。このオブジェクトより長く生存させる
    /// @param renderer      合成の部品
    /// @param qpc_frequency QPC の 1 秒あたりの刻み数（正の値）
    VideoPipeline(FrameSourceFactory& factory, Renderer renderer, std::int64_t qpc_frequency);
    VideoPipeline(const VideoPipeline&) = delete;
    VideoPipeline& operator=(const VideoPipeline&) = delete;
    ~VideoPipeline();

    // --- コントロールスレッド ---

    /// pa-engine から受け取った状態を反映する。新しいソースと対象の変わったソースの取り込みを
    /// 始め、なくなったソースの取り込みをやめる。結果は take_source_reports() で知らせる。
    /// @param state 検証済みの状態（link_codec のデコードの結果）
    void apply_state(const VideoProgramState& state);

    /// プレビューを作るかを切り替える。
    void set_preview_enabled(bool enabled);

    /// GPU のデバイスを作り直した後、合成の部品を差し替え、喪失していないソースを取り込み直す。
    /// device_lost() を下ろす。
    void replace_renderer(Renderer renderer);

    /// 取り込みの状態の知らせを取り出す（届いた順）。
    [[nodiscard]] std::vector<SourceReport> take_source_reports();

    /// 最新のプレビューの JPEG を取り出す。前に取り出してから作っていなければ std::nullopt。
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> take_preview();

    /// 合成スレッドが使い終えた古い設定（ソース、合成の部品）を破棄する。周期処理で呼ぶ。
    void release_retired();

    // --- どのスレッドからも ---

    /// GPU のデバイスが失われたら true。replace_renderer() まで合成しない。
    [[nodiscard]] bool device_lost() const noexcept {
        return device_lost_.load(std::memory_order_acquire);
    }

    /// 観測値。
    [[nodiscard]] PipelineStats stats() const noexcept;

    /// 合成したフレームの待ち行列（エンコードスレッドが開いて読む）。
    [[nodiscard]] ComposedFrameQueue& encoder_queue() noexcept {
        return encoder_queue_;
    }

    // --- 合成スレッド ---

    /// 合成の周期の処理。周期の時刻になっていれば、最新の周期を 1 枚だけ合成する。
    /// プレビューを購読しておらず、エンコーダーの待ち行列も閉じていれば、合成しない（GPU を
    /// 使わない）。
    /// @param now_qpc 今の QPC
    /// @return 次に起きる時刻（QPC）
    [[nodiscard]] std::int64_t compose_tick(std::int64_t now_qpc);

private:
    class SourceSlot;
    struct LiveSource;
    struct ComposeConfig;

    /// コントロールスレッドが持つ、ソース 1 つの状態。
    struct SourceEntry {
        VideoSource source;
        /// 取り込み中のソース。始められなかったか、デバイスの喪失で作り直し待ちなら nullptr。
        std::shared_ptr<LiveSource> live;
        /// 喪失したか、この PC で使えない。対象が変わるまで取り込み直さない。
        bool lost = false;
        /// 取り込みを始めるたびに進める番号。前の対象の喪失の知らせを見分ける。
        std::uint64_t incarnation = 0;
    };

    // コントロールスレッド。
    void start_source(SourceEntry& entry);
    void publish();
    // どのスレッドからも（SourceSlot が呼ぶ）。
    void on_slot_lost(const std::string& source_id, std::uint64_t incarnation);
    // 合成スレッド。
    void adopt_config();
    void compose(const ComposeConfig& config, std::int64_t compose_qpc, bool want_preview,
                 bool want_encoder);

    FrameSourceFactory& factory_;
    const std::int64_t qpc_frequency_;

    // --- コントロールスレッドだけが触る ---
    Renderer renderer_;
    VideoCanvas canvas_;
    std::optional<VideoScene> program_;
    std::string media_folder_;
    bool preview_enabled_ = false;
    std::map<std::string, SourceEntry> sources_;
    std::vector<SourceReport> reports_;
    std::uint64_t next_incarnation_ = 1;
    std::uint64_t generation_ = 0;
    /// 置き換えた設定と、それを置き換えた設定の世代。合成スレッドがその世代に移ったら破棄する。
    std::vector<std::pair<std::shared_ptr<const ComposeConfig>, std::uint64_t>> retired_;

    // --- コントロールスレッドが作り、合成スレッドが取り込む ---
    std::mutex config_mutex_;
    std::shared_ptr<const ComposeConfig> pending_;
    /// 合成スレッドが取り込んだ設定の世代。
    std::atomic<std::uint64_t> adopted_generation_{0};

    // --- 合成スレッドだけが触る ---
    std::shared_ptr<const ComposeConfig> current_;
    CompositionClock clock_;
    bool clock_started_ = false;
    std::int64_t next_index_ = 0;
    std::int64_t next_preview_qpc_ = 0;
    /// 合成の 1 周期で使う作業領域（周期ごとに確保し直さないため）。
    std::vector<SourceFrameInfo> frame_infos_;
    std::vector<FrameRef> frame_refs_;
    std::vector<ComposeItem> compose_items_;

    // --- どのスレッドからも ---
    std::mutex lost_mutex_;
    std::vector<std::pair<std::string, std::uint64_t>> lost_;
    std::mutex preview_mutex_;
    std::optional<std::vector<std::uint8_t>> preview_;
    ComposedFrameQueue encoder_queue_;
    std::atomic<bool> device_lost_{false};
    std::atomic<std::uint64_t> composed_{0};
    std::atomic<std::uint64_t> skipped_{0};
    std::atomic<std::uint64_t> encoder_dropped_{0};
    std::atomic<std::uint64_t> failures_{0};
};

}  // namespace vocroz::video
