// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機の MIDI の入力（MIDI デバイスと子機の MIDI）を操作するポート。
// session は、適用中のルーティングの MIDI の経路が参照するデバイスだけを開くよう求め、
// オペレーターの Panic の操作をすべての入力へ伝える。デバイスの開閉と、キューへの Panic の
// 伝え方（スレッドの移し方）はコンポジションルートが実装する
// （docs/adr/0056-instrument-and-midi-routing.md）。
#pragma once

#include <string>
#include <vector>

namespace vocroz::session {

/// MIDI の入力の操作。
/// スレッド安全性: コントロールスレッドから呼ぶ。実装はブロックしない。
class MidiInputControl {
public:
    virtual ~MidiInputControl() = default;

    /// 開く MIDI デバイスを置き換える。一覧にないデバイスは、キューに Panic を求めてから閉じる。
    /// 今つながっていないデバイスは、つながったときに開く。開けなかったことは知らせない
    /// （ログに残し、デバイスの一覧には出し続ける）。
    /// @param device_ids 開くデバイスのポートの永続 ID
    virtual void use_devices(std::vector<std::string> device_ids) = 0;

    /// すべての MIDI の入力（MIDI デバイスと子機）のキューに Panic
    /// を求める。グラフは次のブロックで、 すべての経路の発音中のノートに Note Off
    /// を、踏まれたペダルにサステインのオフを送る。
    virtual void panic_all() = 0;
};

}  // namespace vocroz::session
