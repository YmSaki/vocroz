// SPDX-License-Identifier: AGPL-3.0-only
//
// remote-pa の単一インスタンス化の Win32 の部分（docs/adr/0007-launch-interface.md、
// docs/adr/0048-single-instance-forwarding.md）。
// 範囲の名前（instance_scope.h）から、名前付きミューテックスと引数を渡すパイプの名前を作り、
// ミューテックスで「この範囲の最初のインスタンスか」を判定する。パイプの作成と接続は ipc の
// make_pipe_server() と connect_pipe_client() を使う（ACL と所有者の確認を ipc にまとめるため）。
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "launch_options.h"

namespace vocroz::pa_desktop::win {

/// 単一インスタンスの範囲と、その範囲のミューテックス。
/// スレッド安全性: メインスレッドで作り、同じスレッドで破棄する。
class Win32SingleInstance {
public:
    /// 範囲を決め、ミューテックスを作る（すでにあれば開く）。
    /// @param data_dir データフォルダの絶対パス
    /// @param mode     動作モード
    /// @return 範囲。ユーザーの SID を取得できないかミューテックスを作れなければ std::nullopt
    [[nodiscard]] static std::optional<Win32SingleInstance> acquire(
        const std::filesystem::path& data_dir, Mode mode);

    /// ミューテックスを閉じる。最初のインスタンスが閉じると、範囲が空く。
    ~Win32SingleInstance();
    Win32SingleInstance(Win32SingleInstance&& other) noexcept;
    Win32SingleInstance& operator=(Win32SingleInstance&& other) noexcept;
    Win32SingleInstance(const Win32SingleInstance&) = delete;
    Win32SingleInstance& operator=(const Win32SingleInstance&) = delete;

    /// この範囲の最初のインスタンスなら true。false
    /// なら、同じ範囲のインスタンスがすでに動いている。
    [[nodiscard]] bool first() const noexcept;

    /// 引数を渡すパイプの名前（`\\.\pipe\<範囲の名前>`）。
    [[nodiscard]] const std::wstring& pipe_name() const noexcept;

private:
    Win32SingleInstance(void* mutex, bool first, std::wstring pipe_name) noexcept;

    void* mutex_ = nullptr;  // HANDLE。windows.h をヘッダーに出さないため void* で持つ
    bool first_ = false;
    std::wstring pipe_name_;
};

/// 既存のインスタンスが自分のウィンドウを前面に出せるよう許可する。
/// Windows は、利用者の操作で起動したばかりの前面のプロセスにだけ前面化を許すので、2 つ目の
/// インスタンスが引数を渡す前に許可を譲る。失敗しても受け渡しは続ける（前面に出ないだけ）。
void allow_existing_instance_to_come_forward();

}  // namespace vocroz::pa_desktop::win
