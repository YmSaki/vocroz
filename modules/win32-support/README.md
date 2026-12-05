# win32-support

複数のアダプターが同じ知識として使う Win32 のヘルパーを持つ、アダプターレイヤーのモジュールです。
ポートは実装せず、ほかのアダプターの `src/win/` から使われます（[ADR-0047](../../docs/adr/0047-win32-support-module.md)）。
`common` にだけ依存し、AGENTS.md 4.2 の許可リストにあるアダプター（`device`、`capture`）と `apps/` が依存してよいです。

## 責務

- 呼び出したスレッドでの COM の初期化と解除（`ComApartment`）。すでに STA のスレッドではそのまま使う
- `CoTaskMemAlloc` で確保されたメモリとハンドルの RAII（`CoTaskMemPtr`、`UniqueHandle`）
- オーディオスレッドの MMCSS の「Pro Audio」への登録（`MmcssRegistration`、ADR-0008）

WASAPI の HRESULT の分類やログの書き方など、モジュールごとに規則やエラーの型が違うものは持ちません（各アダプター）。

## 公開 API

| ヘッダー | 内容 | 呼ぶスレッド |
| --- | --- | --- |
| `vocroz/win32_support/com_utils.h` | `ComApartment`、`CoTaskMemPtr`、`UniqueHandle` | どのスレッドからでもよい。`ComApartment` は生成と破棄を同じスレッドで行う |
| `vocroz/win32_support/mmcss_registration.h` | `MmcssRegistration` | 登録するスレッド（オーディオスレッドのループの外側）。生成と破棄を同じスレッドで行う |

```cpp
using namespace vocroz;

void audio_thread_main() {
    const win32_support::ComApartment com;
    const win32_support::MmcssRegistration mmcss;  // 登録できなくても音は扱えるので、ログに残すだけ
    // ...
}
```

## テスト

Win32 を呼ぶので、モジュールもテストも Windows でだけビルドします。
