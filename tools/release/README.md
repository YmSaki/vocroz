# tools/release

リリースの担当者が手元で使う、更新マニフェストの鍵の生成と署名のツールです。
マニフェストの形式は `docs/adr/0013-installer-and-updater.md` と `docs/adr/0057-update-manifest-expiry.md`、
鍵の持ち方と切り替えは `docs/adr/0065-update-signing-key-rotation.md` にあります。

## コマンド

```sh
go run . keygen -out <秘密鍵のファイル>     # 鍵を作り、公開鍵を表示する（既存のファイルは上書きしない）
go run . pubkey -key <秘密鍵のファイル>     # 秘密鍵から公開鍵を表示する（署名はしない）
go run . sign -key <秘密鍵のファイル> -version <版> -url <URL> -package <ZIP> \
  [-publisher <発行者>] [-valid-days <日数> | -expires <YYYY-MM-DDTHH:MM:SSZ>]
```

`sign` は署名したマニフェストを標準出力に書きます。有効期限は既定で 30 日後（上限 90 日）です。

## 鍵の組

`pa-updater` は 2 つの公開鍵を埋め込み、どちらかで署名したマニフェストを受け付けます。

| 鍵 | 使いみち | 公開鍵を渡す先 | 秘密鍵の置き場所 |
| --- | --- | --- | --- |
| 現用 | 毎回のマニフェストの署名 | CMake の `VOCROZ_UPDATE_PUBLIC_KEY`（リリースでは Variables の同名の値） | CI の Secrets の `VOCROZ_UPDATE_SIGNING_KEY` と、担当者のオフラインの控え |
| 予備 | 鍵の切り替えのときだけ | CMake の `VOCROZ_UPDATE_BACKUP_PUBLIC_KEY`（同上） | オフラインの媒体 2 つを別々の場所に。CI とネットワークにつながる PC には置かない |

秘密鍵はリポジトリ、Issue、チャット、ログに貼りません。

## 最初の準備（最初のリリースの前に 1 回）

1. ネットワークから切り離した PC で、現用と予備の鍵を作る。

    ```sh
    go run . keygen -out current.key   # 表示された公開鍵を控える
    go run . keygen -out backup.key    # 表示された公開鍵を控える
    ```

2. `current.key` の中身を Secrets の `VOCROZ_UPDATE_SIGNING_KEY` に登録し、控えをオフラインの媒体に移す。
3. `backup.key` を 2 つのオフラインの媒体（例: 暗号化した USB メモリ 2 本）に移し、現用の控えとは別の場所に 1 つずつ保管する。
4. 2 つの公開鍵を Variables の `VOCROZ_UPDATE_PUBLIC_KEY` と `VOCROZ_UPDATE_BACKUP_PUBLIC_KEY` に登録する。
5. PC に残った鍵のファイルを消す。

## 定期の確認（リリースの前と、少なくとも年に 1 回）

保管している鍵を媒体から読めること、埋め込んだ公開鍵と対になっていることを、署名せずに確かめます。

```sh
go run . pubkey -key <媒体の上の backup.key>   # Variables の VOCROZ_UPDATE_BACKUP_PUBLIC_KEY と同じか
go run . pubkey -key <媒体の上の current.key>  # Variables の VOCROZ_UPDATE_PUBLIC_KEY と同じか
```

読めない媒体や一致しない鍵があれば、残った鍵が使えるうちに下の切り替えを行います。

## 鍵の切り替え

現用の鍵を失ったとき、漏れたとき、担当者の交代などで計画して替えるとき、どれも同じ手順で、予備を現用に上げて新しい予備を作ります。
今の組を「現用 K0、予備 K1」とします。

1. ネットワークから切り離した PC で、新しい予備 K2 を作る。

    ```sh
    go run . keygen -out k2.key       # 表示された公開鍵を控える
    go run . pubkey -key <媒体の上の k1.key>   # Variables の予備の公開鍵と同じか確かめる
    ```

2. Variables の `VOCROZ_UPDATE_PUBLIC_KEY` を K1 の公開鍵に、`VOCROZ_UPDATE_BACKUP_PUBLIC_KEY` を K2 の公開鍵に替える。
3. Secrets の `VOCROZ_UPDATE_SIGNING_KEY` を K1 に替える。
4. 版を上げてリリースのワークフローを動かす。マニフェストは K1 で署名される。K0 と K1 を信頼する今の利用者は、この版へ更新すると K1 と K2 を信頼するようになる。
5. K2 を「最初の準備」の 3 のとおりに保管し、K1 の控えをオフラインに 1 つ残す。K0 は、失ったのでなければ破棄する。

### 鍵が漏れたとき

- 上の切り替えを、直す変更がなくてもすぐに行う。漏れた鍵では二度と署名しない。
- GitHub の Security Advisory で、漏れた鍵の公開鍵、切り替えた版、更新できない利用者の再インストールの方法を知らせる。
- 切り替えた版へ更新するまでの利用者は、配信の経路を握った攻撃者に偽の更新を配られうる（ADR-0065 の「結果」）。

### 現用と予備の両方を失った、または漏れたとき

再インストールなしでは直せません。新しい鍵の組を作り、それを埋め込んだインストーラーを配り、Security Advisory で利用者に再インストールを頼みます。
