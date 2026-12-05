# 0047. 複数のアダプターが使う Win32 のヘルパーを win32-support に置く

- 状態: 採用（2026-12-05）

## コンテキスト

`device`（WASAPI の入出力、ADR-0023）と `capture`（WASAPI のループバック、ADR-0035）は、どちらも次の Win32 の知識を使う。

- オーディオスレッドでの COM の初期化と解除。すでに STA のスレッドではそのまま使う（`ComApartment`）
- `CoTaskMemAlloc` で確保されたメモリとハンドルの RAII（`CoTaskMemPtr`、`UniqueHandle`）
- オーディオスレッドの MMCSS の「Pro Audio」への登録（`MmcssRegistration`、ADR-0008）

アダプター同士は依存できない（AGENTS.md 4.1）ので、`capture` は `device` の `src/win/com_utils` と `src/win/mmcss_registration` を名前空間だけ変えて写していた（Issue #79）。
一方を直せばもう一方も同じように直す必要がある、知識の重複である（AGENTS.md 第 11 節）。
AGENTS.md の地図には、複数のアダプターが使う Win32 のヘルパーの置き場所がなかった。

候補は次の 2 つだった。

1. Win32 のヘルパーだけを持つ、アダプターレイヤーの共通モジュールを設ける
2. `common` に `src/win/` を認め、Win32 のヘルパーを置く

## 決定

- アダプターレイヤーに `modules/win32-support`（ターゲット `vocroz::win32_support`、名前空間 `vocroz::win32_support`）を設ける。
- 持つのは、複数のアダプターが同じ知識として使う Win32 のヘルパーだけにする。今は `ComApartment`、`CoTaskMemPtr`、`UniqueHandle`（`com_utils.h`）と `MmcssRegistration`（`mmcss_registration.h`）。
- ポートは実装しない。そのため、ほかのアダプターと違い、具象クラスを公開ヘッダー（`include/vocroz/win32_support/`）に出し、`factories.h` は持たない。
- 依存してよいのは `common` だけにする。
- `win32-support` に依存してよいのは、AGENTS.md 4.2 の許可リストに載せたアダプター（今は `device` と `capture`）と `apps/` にする。アダプター同士の依存の禁止（AGENTS.md 4.1）の、唯一の例外とする。ほかのアダプターが使うときは、4.2 の表と `cmake/DependencyRules.cmake` を更新する PR を先に出す。
- Win32 の API しか持たないので、Windows でだけビルドする（Linux の configure では `return()` し、ターゲットを作らない）。
- WASAPI の HRESULT の分類（`to_device_error()`）とログの書き方（`log_hresult()`）は移さない。分類の規則（`AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED` の扱い）とログの接頭辞がモジュールごとに違い、`audio-core` の `AudioDeviceError` に依存するため。

## 理由

- `common` は OS に依存しない共通基盤で、ドメインからも使う（AGENTS.md 2.1）。Win32 の型（`HANDLE`、`windows.h`）を `common` の公開ヘッダーに出すと、ドメインから Win32 が見えるようになり、ドメインを Linux の CI で OS なしにテストする前提（AGENTS.md 2.1）が崩れやすい。
- アダプターレイヤーの別モジュールにすれば、ドメインからの依存は 4.1 の規則のまま禁止でき、例外はアダプターから `win32-support` への依存の 1 本だけに限られる。
- `win32-support` は `common` にしか依存せず、ポートもドメインの型も持たないので、ほかのアダプターに依存されても循環依存は生じない。
- アダプター同士の依存を一般に許すと、アダプターの実装の詳細に別のアダプターが結びつく。対象を「Win32 のヘルパーだけを持つモジュール」に絞れば、その心配はない。

## 結果

- `device` と `capture` の `src/win/` から、`com_utils` の RAII と `mmcss_registration` の重複がなくなる。`capture` の `src/win/com_utils` には、HRESULT の分類とログだけが残る。
- 動作は変わらない（同じ Win32 の呼び出しを同じ順で行う）。
- `ipc` の `src/win/win32_handle.h` にも、ムーブできる `UniqueHandle` がある。形が近いが、今は `ipc` だけが使う。共通化するかは、次の定期リファクタリングで、使う側の要件（ムーブの要否）とあわせて判断する。
- データフォルダの既定（`%LOCALAPPDATA%\VOCROZ`）の解決など、ほかの Win32 の知識も、複数のアダプターが使うならここに置ける。
