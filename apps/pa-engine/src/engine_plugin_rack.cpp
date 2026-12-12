// SPDX-License-Identifier: AGPL-3.0-only
//
// engine_plugin_rack.h の実装。

#include "engine_plugin_rack.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>
#include <utility>

namespace vocroz::engine {

namespace session = vocroz::session;

/// メッセージスレッドの上の状態。post だけはグラフを手放したスレッドからも読むので mutex で守る。
struct EnginePluginRack::State {
    /// 読み込んだインスタンス 1 つ。
    struct Entry {
        std::unique_ptr<session::PluginInstance> instance;
        /// 読み込んだプラグインの識別子。取った状態がどのプラグインのものかを session に返す。
        std::string plugin_id;
        /// インスタンスが返した処理。グラフにはこれを指す別の共有ポインターを渡す。
        std::shared_ptr<audio_core::PluginProcessor> processor;
        /// session が手放した（release() した）。
        bool released = false;
        /// グラフに渡した処理の参照がまだ残っている。
        bool held_by_graph = false;
    };

    explicit State(Ports p) : ports(std::move(p)) {}

    bool post(Task task) {
        const std::lock_guard lock{post_mutex};
        return accepting && ports.post(std::move(task));
    }

    void stop_posting() {
        const std::lock_guard lock{post_mutex};
        accepting = false;
    }

    // インスタンスはエディターを閉じてから破棄する。エディターはインスタンスを参照するため。
    void destroy(std::map<std::uint64_t, Entry>::iterator it) {
        if (editors) {
            editors->close(*it->second.instance);
        }
        entries.erase(it);
    }

    // 挿入 1 つの状態を取る。取れなければ警告を残して std::nullopt。
    std::optional<session::SavedPluginState> capture(const std::string& insert_id, Entry& entry) {
        auto saved = entry.instance->save_state();
        if (!saved) {
            ports.logger.log(common::LogLevel::kWarning, "プラグインの状態を取れませんでした");
            return std::nullopt;
        }
        return session::SavedPluginState{insert_id, entry.plugin_id, std::move(saved).value()};
    }

    // 実行の場所のローダー。なければ作る。
    session::PluginLoader& loader_for(session::PluginExecution execution) {
        auto& loader =
            execution == session::PluginExecution::kInProcess ? in_process_loader : isolated_loader;
        if (!loader) {
            loader = ports.make_loader(execution);
        }
        if (!editors) {
            editors = ports.make_editor_host();
        }
        return *loader;
    }

    // 読み込み、saved を戻し、結果を返す。
    void load_now(const std::string& insert_id, session::PluginLoadTicket ticket,
                  const session::PluginDescription& description,
                  const std::vector<std::uint8_t>& saved, session::PluginExecution execution) {
        auto loaded = loader_for(execution).load(description);
        if (!loaded) {
            ports.logger.log(common::LogLevel::kWarning, "挿入のプラグインを読み込めませんでした");
            ports.deliver(insert_id, ticket, common::make_unexpected(loaded.error()));
            return;
        }
        const auto serial = next_serial++;
        Entry entry;
        entry.instance = std::move(loaded).value();
        entry.plugin_id = description.identifier;
        // グラフに渡す前に戻す。戻した後の状態で音を出し始めるため。戻せなくても既定の状態で使う。
        if (!saved.empty() && !entry.instance->restore_state(saved)) {
            ports.logger.log(common::LogLevel::kWarning,
                             "保存したプラグインの状態を戻せなかったため、既定の状態で使います");
        }
        entry.processor = entry.instance->processor();
        entry.held_by_graph = true;
        auto* raw = entry.processor.get();
        entries.emplace(serial, std::move(entry));
        current[insert_id] = serial;
        // グラフが最後の参照を手放したら、メッセージスレッドで破棄してよいかを確かめる。
        // 状態は弱参照で持ち、ラックの破棄後に手放されても何もしない。
        const std::weak_ptr<State> weak = self;
        std::shared_ptr<audio_core::PluginProcessor> handed{
            raw, [weak, serial](audio_core::PluginProcessor* /*unused*/) {
                if (const auto owner = weak.lock()) {
                    std::ignore = owner->post([weak, serial] {
                        if (const auto s = weak.lock()) {
                            s->graph_released(serial);
                        }
                    });
                }
            }};
        ports.deliver(insert_id, ticket, std::move(handed));
    }

    // 挿入の今のインスタンスを手放す。エディターはすぐ閉じ、グラフが処理を手放していれば破棄する。
    void release_now(const std::string& insert_id) {
        const auto found = current.find(insert_id);
        if (found == current.end()) {
            return;
        }
        const auto it = entries.find(found->second);
        current.erase(found);
        if (it == entries.end()) {
            return;
        }
        it->second.released = true;
        if (editors) {
            // 外した挿入のエディターは、グラフが処理を手放す前でもすぐに閉じる。
            editors->close(*it->second.instance);
        }
        if (!it->second.held_by_graph) {
            destroy(it);
        }
    }

    void graph_released(std::uint64_t serial) {
        const auto it = entries.find(serial);
        if (it == entries.end()) {
            return;
        }
        it->second.held_by_graph = false;
        if (it->second.released) {
            destroy(it);
        }
    }

    Ports ports;
    std::mutex post_mutex;
    bool accepting = true;
    // 自分を指す弱参照。グラフに渡す処理の削除子が、ラックの破棄後に状態を触らないために使う。
    std::weak_ptr<State> self;
    // ここから下はメッセージスレッドからだけ触る。
    std::unique_ptr<session::PluginLoader> isolated_loader;
    std::unique_ptr<session::PluginLoader> in_process_loader;
    std::unique_ptr<session::PluginEditorHost> editors;
    std::map<std::uint64_t, Entry> entries;
    /// 挿入の entity_id から、今のインスタンスの通し番号を引く。同じ entity_id で挿し直した
    /// とき、前のインスタンスと取り違えないよう、インスタンスは通し番号で区別する。
    std::map<std::string, std::uint64_t, std::less<>> current;
    std::uint64_t next_serial = 1;
};

EnginePluginRack::EnginePluginRack(Ports ports)
    : state_(std::make_shared<State>(std::move(ports))) {
    state_->self = state_;
}

EnginePluginRack::~EnginePluginRack() {
    // destroy_all() を呼ばずに破棄されても、手放された処理がこのオブジェクトの後で
    // メッセージスレッドへ積もうとしないようにする。
    state_->stop_posting();
}

void EnginePluginRack::load(const std::string& insert_id, session::PluginLoadTicket ticket,
                            const session::PluginDescription& description,
                            std::span<const std::uint8_t> saved_state,
                            session::PluginExecution execution) {
    auto state = state_;
    std::vector<std::uint8_t> saved{saved_state.begin(), saved_state.end()};
    const bool posted =
        state->post([state, insert_id, ticket, description, saved = std::move(saved), execution] {
            state->load_now(insert_id, ticket, description, saved, execution);
        });
    if (!posted) {
        // メッセージスレッドが止まっている。結果を返さないので、挿入は読み込み中のまま無音になる。
        state->ports.logger.log(common::LogLevel::kWarning,
                                "メッセージスレッドが動いていないため、プラグインを読み込めません");
    }
}

void EnginePluginRack::reload(const std::string& insert_id, session::PluginLoadTicket ticket,
                              const session::PluginDescription& description,
                              std::span<const std::uint8_t> fallback_state,
                              session::PluginExecution execution) {
    auto state = state_;
    std::vector<std::uint8_t> fallback{fallback_state.begin(), fallback_state.end()};
    const bool posted = state->post([state, insert_id, ticket, description,
                                     fallback = std::move(fallback), execution] {
        // 今のインスタンスから状態を取れれば、それを戻す（オペレーターが最後に保存した後に変えた
        // パラメーターを失わないため）。ホストが落ちていれば取れないので、最後に保存した状態を戻す
        // （docs/adr/0063-plugin-out-of-process.md）。
        std::vector<std::uint8_t> saved = fallback;
        if (const auto found = state->current.find(insert_id); found != state->current.end()) {
            if (const auto it = state->entries.find(found->second); it != state->entries.end()) {
                if (auto taken = state->capture(insert_id, it->second)) {
                    saved = std::move(taken->state);
                }
            }
        }
        state->release_now(insert_id);
        state->load_now(insert_id, ticket, description, saved, execution);
    });
    if (!posted) {
        state->ports.logger.log(
            common::LogLevel::kWarning,
            "メッセージスレッドが動いていないため、プラグインを読み込み直せません");
    }
}

void EnginePluginRack::capture_states(std::vector<std::string> insert_ids) {
    auto state = state_;
    const bool posted = state->post([state, insert_ids = std::move(insert_ids)] {
        std::vector<session::SavedPluginState> captured;
        for (const auto& insert_id : insert_ids) {
            const auto current = state->current.find(insert_id);
            if (current == state->current.end()) {
                // 状態を取る前に外された。
                continue;
            }
            const auto it = state->entries.find(current->second);
            if (it == state->entries.end()) {
                continue;
            }
            if (auto one = state->capture(insert_id, it->second)) {
                captured.push_back(std::move(*one));
            }
        }
        state->ports.captured(std::move(captured));
    });
    if (!posted) {
        // 結果を返さないので、保存してある状態はそのまま残る。
        state->ports.logger.log(
            common::LogLevel::kWarning,
            "メッセージスレッドが動いていないため、プラグインの状態を取れません");
    }
}

std::vector<session::SavedPluginState> EnginePluginRack::capture_all() {
    std::vector<session::SavedPluginState> captured;
    for (const auto& [insert_id, serial] : state_->current) {
        const auto it = state_->entries.find(serial);
        if (it == state_->entries.end()) {
            continue;
        }
        if (auto one = state_->capture(insert_id, it->second)) {
            captured.push_back(std::move(*one));
        }
    }
    return captured;
}

void EnginePluginRack::release(const std::string& insert_id) {
    auto state = state_;
    std::ignore = state->post([state, insert_id] { state->release_now(insert_id); });
}

void EnginePluginRack::open_editor(const std::string& insert_id, const std::string& title) {
    auto state = state_;
    const bool posted = state->post([state, insert_id, title] {
        const auto current = state->current.find(insert_id);
        if (current == state->current.end() || !state->editors) {
            // 開く前に外された。外した挿入のエディターは開かない。
            return;
        }
        const auto it = state->entries.find(current->second);
        if (it == state->entries.end()) {
            return;
        }
        if (!state->editors->open(*it->second.instance, title)) {
            state->ports.logger.log(common::LogLevel::kWarning,
                                    "プラグインのエディターを開けませんでした");
            state->ports.editor_failed(insert_id);
        }
    });
    if (!posted) {
        state->ports.logger.log(
            common::LogLevel::kWarning,
            "メッセージスレッドが動いていないため、プラグインのエディターを開けません");
    }
}

void EnginePluginRack::destroy_all() {
    state_->stop_posting();
    if (state_->editors) {
        state_->editors->close_all();
    }
    state_->current.clear();
    state_->entries.clear();
    state_->editors.reset();
    state_->isolated_loader.reset();
    state_->in_process_loader.reset();
}

}  // namespace vocroz::engine
