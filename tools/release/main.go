// SPDX-License-Identifier: AGPL-3.0-only
//
// release: 更新マニフェストの鍵の生成と署名を行う、リリース担当者向けのツール。
//
//	go run . keygen -out <秘密鍵のファイル>
//	    Ed25519 の鍵を作り、秘密鍵（シード）を 16 進数でファイルに書き、公開鍵を表示する。
//	    公開鍵は CMake の VOCROZ_UPDATE_PUBLIC_KEY（現用）か VOCROZ_UPDATE_BACKUP_PUBLIC_KEY（予備）に
//	    渡す。秘密鍵はリポジトリに置かない。
//	go run . pubkey -key <秘密鍵のファイル>
//	    秘密鍵から公開鍵を計算して表示する。保管している鍵が埋め込んだ公開鍵と対になっているかを、
//	    署名せずに確かめるために使う（docs/adr/0065-update-signing-key-rotation.md）。
//	go run . sign -key <秘密鍵のファイル> -version <版> -url <URL> -package <ZIP> [-publisher <発行者>]
//	    [-valid-days <日数> | -expires <UTC の日時>]
//	    パッケージの SHA-256 とサイズを計算し、署名したマニフェストを標準出力に書く。
//	    有効期限は既定で 30 日後。期限が来る前に、同じ内容で署名し直したマニフェストを置く
//	    （docs/adr/0057-update-manifest-expiry.md）。
//	go run . notices [-root <リポジトリのルート>] [-check]
//	    第三者のコンポーネントの一覧（licenses/components.json）をリポジトリの依存と照合し、
//	    ライセンス文をまとめた licenses/THIRD-PARTY-NOTICES.txt を書く。-check では書かずに、
//	    照合の結果と生成物が最新かだけを確かめる（docs/adr/0062-third-party-notices-and-release.md）。
//	go run . sbom -version <版> -source-url <URL> [-revision <コミット>] [-out <ファイル>] [-root <ルート>]
//	    同じ一覧から、配布物の SBOM（CycloneDX 1.6 の JSON）を書く。
package main

import (
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"flag"
	"fmt"
	"io"
	"os"
	"strings"
	"time"
)

// defaultValidDays は有効期限の既定の日数。期限までは過去の正規のマニフェストで更新を
// 止められるので短いほど安全だが、署名し直しを忘れると全員が更新を確認できなくなる。
// 月に 1 回の署名し直しで間に合う長さにする。
const defaultValidDays = 30

// maxValidDays は有効期限の上限の日数。長い期限で署名すると freeze 攻撃を防ぐ意味が
// なくなるので、誤って長くしないように上限を設ける。
const maxValidDays = 90

func main() {
	if len(os.Args) < 2 {
		usage()
	}
	var err error
	switch os.Args[1] {
	case "keygen":
		err = runKeygen(os.Args[2:])
	case "pubkey":
		err = runPubkey(os.Args[2:])
	case "sign":
		err = runSign(os.Args[2:])
	case "notices":
		fs := flag.NewFlagSet("notices", flag.ExitOnError)
		root := fs.String("root", "../..", "リポジトリのルート")
		check := fs.Bool("check", false, "書かずに、一覧の照合と生成物が最新かだけを確かめる")
		_ = fs.Parse(os.Args[2:])
		err = runNotices(*root, *check)
	case "sbom":
		err = runSbom(os.Args[2:])
	default:
		usage()
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		os.Exit(1)
	}
}

func usage() {
	fmt.Fprintln(os.Stderr, "usage: release keygen -out <file> | release pubkey -key <file> | release sign -key <file> -version <v> -url <url> -package <zip> [-publisher <name>] [-valid-days <n> | -expires <YYYY-MM-DDTHH:MM:SSZ>] | release notices [-root <dir>] [-check] | release sbom -version <v> -source-url <url> [-revision <sha>] [-out <file>]")
	os.Exit(2)
}

func runKeygen(args []string) error {
	fs := flag.NewFlagSet("keygen", flag.ExitOnError)
	out := fs.String("out", "", "秘密鍵（シード）を書くファイル")
	_ = fs.Parse(args)
	if *out == "" {
		return fmt.Errorf("-out を指定してください")
	}
	public, private, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		return fmt.Errorf("鍵を生成できません: %w", err)
	}
	// 既存の鍵を誤って上書きしないよう、O_EXCL で新規作成だけを許す。
	f, err := os.OpenFile(*out, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
	if err != nil {
		return fmt.Errorf("秘密鍵のファイルを作れません: %w", err)
	}
	defer f.Close()
	if _, err := fmt.Fprintln(f, hex.EncodeToString(private.Seed())); err != nil {
		return fmt.Errorf("秘密鍵を書けません: %w", err)
	}
	fmt.Println(hex.EncodeToString(public))
	return nil
}

func runPubkey(args []string) error {
	fs := flag.NewFlagSet("pubkey", flag.ExitOnError)
	keyPath := fs.String("key", "", "秘密鍵（シード）のファイル")
	_ = fs.Parse(args)
	if *keyPath == "" {
		return fmt.Errorf("-key を指定してください")
	}
	key, err := loadKey(*keyPath)
	if err != nil {
		return err
	}
	fmt.Println(publicKeyHex(key))
	return nil
}

// publicKeyHex は秘密鍵に対応する公開鍵を、CMake に渡す表記（64 桁の小文字の 16 進数）で返す。
func publicKeyHex(key ed25519.PrivateKey) string {
	return hex.EncodeToString(key.Public().(ed25519.PublicKey))
}

func runSign(args []string) error {
	fs := flag.NewFlagSet("sign", flag.ExitOnError)
	keyPath := fs.String("key", "", "秘密鍵（シード）のファイル")
	version := fs.String("version", "", "更新後のバージョン")
	url := fs.String("url", "", "パッケージの HTTPS の URL")
	packagePath := fs.String("package", "", "パッケージ（ZIP）のファイル")
	publisher := fs.String("publisher", "", "Authenticode の発行者。空なら検証しない")
	validDays := fs.Int("valid-days", defaultValidDays, "今から何日後を有効期限にするか")
	expiresText := fs.String("expires", "", "有効期限を UTC の日時（YYYY-MM-DDTHH:MM:SSZ）で直接指定する。過去の日時も指定できる（期限切れの確認用）")
	_ = fs.Parse(args)
	if *keyPath == "" || *version == "" || *url == "" || *packagePath == "" {
		return fmt.Errorf("-key、-version、-url、-package を指定してください")
	}
	validDaysSet := false
	fs.Visit(func(f *flag.Flag) {
		if f.Name == "valid-days" {
			validDaysSet = true
		}
	})
	expires, err := resolveExpires(time.Now(), *validDays, validDaysSet, *expiresText)
	if err != nil {
		return err
	}
	key, err := loadKey(*keyPath)
	if err != nil {
		return err
	}
	digest, size, err := hashFile(*packagePath)
	if err != nil {
		return err
	}
	body, err := Manifest{Version: *version, URL: *url, SHA256: digest, Size: size, Publisher: *publisher, Expires: expires}.Body()
	if err != nil {
		return err
	}
	fmt.Print(Sign(body, key))
	return nil
}

// resolveExpires は -valid-days と -expires から有効期限を決める。
// now を引数で受け取るのは、テストで時刻を固定するため。
func resolveExpires(now time.Time, validDays int, validDaysSet bool, expiresText string) (time.Time, error) {
	limit := now.Add(maxValidDays * 24 * time.Hour)
	if expiresText != "" {
		if validDaysSet {
			return time.Time{}, fmt.Errorf("-valid-days と -expires は同時に指定できません")
		}
		expires, err := time.Parse(expiresLayout, expiresText)
		if err != nil {
			return time.Time{}, fmt.Errorf("-expires は YYYY-MM-DDTHH:MM:SSZ の形で指定します: %w", err)
		}
		if expires.After(limit) {
			return time.Time{}, fmt.Errorf("-expires は %d 日後までにします", maxValidDays)
		}
		return expires, nil
	}
	if validDays < 1 || validDays > maxValidDays {
		return time.Time{}, fmt.Errorf("-valid-days は 1 から %d までにします", maxValidDays)
	}
	return now.Add(time.Duration(validDays) * 24 * time.Hour), nil
}

func loadKey(path string) (ed25519.PrivateKey, error) {
	text, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("秘密鍵を読めません: %w", err)
	}
	seed, err := hex.DecodeString(strings.TrimSpace(string(text)))
	if err != nil || len(seed) != ed25519.SeedSize {
		return nil, fmt.Errorf("秘密鍵の形式が正しくありません")
	}
	return ed25519.NewKeyFromSeed(seed), nil
}

func hashFile(path string) (string, uint64, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", 0, fmt.Errorf("パッケージを開けません: %w", err)
	}
	defer f.Close()
	h := sha256.New()
	n, err := io.Copy(h, f)
	if err != nil {
		return "", 0, fmt.Errorf("パッケージを読めません: %w", err)
	}
	return hex.EncodeToString(h.Sum(nil)), uint64(n), nil
}
