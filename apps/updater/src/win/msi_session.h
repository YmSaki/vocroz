// SPDX-License-Identifier: AGPL-3.0-only
//
// MSI のカスタムアクションから見た、実行中のインストールの操作（プロパティ、ログ、メッセージ）。
// vocroz-uninstall-actions.dll の中だけで使う。
#pragma once

// clang-format off
#include <windows.h>
#include <msiquery.h>
// clang-format on

#include <string>
#include <string_view>

namespace vocroz::updater::win {

/// カスタムアクションに渡されたインストールのハンドルの薄い包み。ハンドルは所有しない
/// （MSI がカスタムアクションの呼び出しの間だけ有効にしている）。
class MsiSession {
public:
    /// @param install カスタムアクションの引数のハンドル
    explicit MsiSession(MSIHANDLE install) noexcept;

    /// プロパティの値を返す。未設定か読めなければ空文字列。
    /// カスタムアクションを実行しているスレッドから呼ぶ。
    [[nodiscard]] std::wstring property(const wchar_t* name) const;

    /// インストールのログ（/l*v や Burn のパッケージのログ）に 1 行書く。失敗しても何もしない。
    void log(std::wstring_view message) const;

    /// メッセージをインストールの UI に送る。Burn の下では WixStdBA が受け、全画面の UI なら
    /// インストーラーの窓を親にしたモーダルのメッセージボックスで出す。
    /// @param type INSTALLMESSAGE の種類と MB_ のボタンとアイコンの組み合わせ
    /// @param text 本文。[ ] は MSI の書式として解釈されるので含めない
    /// @return MsiProcessMessage の戻り値（IDOK、IDCANCEL など。UI が扱わなければ 0、失敗は -1）
    [[nodiscard]] int process_message(INSTALLMESSAGE type, std::wstring_view text) const;

private:
    MSIHANDLE install_;
};

}  // namespace vocroz::updater::win
