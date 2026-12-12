// SPDX-License-Identifier: AGPL-3.0-only
//
// msi_session.h の実装。

#include "win/msi_session.h"

#include <vector>

#include <msi.h>

namespace vocroz::updater::win {
namespace {

// MSI のハンドルを閉じ忘れないための RAII。
class RecordHandle {
public:
    explicit RecordHandle(unsigned int field_count) noexcept
        : handle_(::MsiCreateRecord(field_count)) {}
    RecordHandle(const RecordHandle&) = delete;
    RecordHandle& operator=(const RecordHandle&) = delete;
    ~RecordHandle() {
        if (handle_ != 0) {
            ::MsiCloseHandle(handle_);
        }
    }

    [[nodiscard]] MSIHANDLE get() const noexcept {
        return handle_;
    }

private:
    MSIHANDLE handle_;
};

}  // namespace

MsiSession::MsiSession(MSIHANDLE install) noexcept : install_(install) {}

std::wstring MsiSession::property(const wchar_t* name) const {
    // 長さが分からないので、まず空のバッファで必要な長さ（終端を除く）を聞いてから読む。
    wchar_t empty[1] = {L'\0'};
    DWORD length = 0;
    UINT result = ::MsiGetPropertyW(install_, name, empty, &length);
    if (result != ERROR_MORE_DATA && result != ERROR_SUCCESS) {
        return {};
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1, L'\0');
    length = static_cast<DWORD>(buffer.size());
    result = ::MsiGetPropertyW(install_, name, buffer.data(), &length);
    if (result != ERROR_SUCCESS) {
        return {};
    }
    return std::wstring{buffer.data(), length};
}

void MsiSession::log(std::wstring_view message) const {
    const RecordHandle record{1};
    if (record.get() == 0) {
        return;
    }
    const std::wstring text{message};
    ::MsiRecordSetStringW(record.get(), 0, text.c_str());
    // ログに残すだけなので、戻り値は見ない。
    static_cast<void>(::MsiProcessMessage(install_, INSTALLMESSAGE_INFO, record.get()));
}

int MsiSession::process_message(INSTALLMESSAGE type, std::wstring_view text) const {
    const RecordHandle record{1};
    if (record.get() == 0) {
        return -1;
    }
    const std::wstring body{text};
    if (::MsiRecordSetStringW(record.get(), 0, body.c_str()) != ERROR_SUCCESS) {
        return -1;
    }
    return ::MsiProcessMessage(install_, type, record.get());
}

}  // namespace vocroz::updater::win
