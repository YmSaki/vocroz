// SPDX-License-Identifier: AGPL-3.0-only
//
// load_bundle_config()（bundle_config.h）の実装。Windows の VST3 のバンドルの形
// （<名前>.vst3/Contents/x86_64-win/<名前>.vst3 が DLL）を前提にする。

#include "bundle_config.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <variant>

#include <windows.h>

namespace vocroz::tools {
namespace {

void debug_print(const std::string& text) {
    OutputDebugStringA(("vocroz-bad-plugin: " + text + "\n").c_str());
}

// この DLL のパス。JUCE の currentExecutableFile は DllMain の後でないと DLL を指さず、
// 静的初期化からも呼ぶため、関数のアドレスから DLL を引く。
std::optional<std::filesystem::path> module_path() {
    HMODULE module = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&module_path), &module) == 0) {
        return std::nullopt;
    }
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length =
            GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return std::nullopt;
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return std::filesystem::path(buffer);
        }
        buffer.resize(buffer.size() * 2);
    }
}

}  // namespace

BadPluginConfig load_bundle_config() noexcept {
    try {
        const auto dll = module_path();
        if (!dll) {
            debug_print("cannot locate the plugin binary; using defaults");
            return {};
        }
        // <bundle>/Contents/x86_64-win/<dll> から <bundle>/Contents/Resources/ へ。
        const auto file = dll->parent_path().parent_path() / L"Resources" / kBundleConfigFileName;
        std::ifstream stream(file, std::ios::binary);
        if (!stream) {
            return {};
        }
        const std::string text{std::istreambuf_iterator<char>(stream),
                               std::istreambuf_iterator<char>()};
        auto parsed = parse_bad_plugin_config(text);
        if (const auto* error = std::get_if<BadPluginConfigError>(&parsed)) {
            debug_print("config line " + std::to_string(error->line) + ": " + error->message +
                        "; using defaults");
            return {};
        }
        return std::get<BadPluginConfig>(parsed);
    } catch (...) {
        // 静的初期化からも呼ぶので、例外を外へ出さない。
        debug_print("failed to read the config; using defaults");
        return {};
    }
}

}  // namespace vocroz::tools
