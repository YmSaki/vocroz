# SPDX-License-Identifier: AGPL-3.0-only
#
# インストーラー（Burn バンドル）と更新パッケージを作る。CI と手元で同じ手順を使う。
# 先に CMake でビルドしておくこと（cmake --build build --config Release）。
#
#   pwsh installer/build.ps1 [-BuildDir build] [-Config Release] [-OutDir out/installer]
#
# 必要なもの: WiX Toolset 5.0.2（dotnet tool install --global wix --version 5.0.2）と、
# 拡張 WixToolset.Util.wixext/5.0.2 と WixToolset.BootstrapperApplications.wixext/5.0.2（1 つずつ wix extension add -g で入れる）。
#
# 出力:
#   VOCROZ-Setup-<版>.exe   配布するインストーラー（vocroz.ja-jp.msi と vocroz.en-us.msi を含む）
#   vocroz-app-<版>.zip     pa-updater 用の更新パッケージ（app-<版>\ の中身）
#   vocroz-app-<版>.zip.sha256
param(
    [string]$BuildDir = 'build',
    [string]$Config = 'Release',
    [string]$OutDir = 'out/installer'
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'signing.ps1')

# WebView2 Evergreen Bootstrapper の固定のダウンロード先（Microsoft の配布ガイドの URL）。
# Bootstrapper は小さく、実行時に最新のランタイムを取得するので、版を固定する必要がない。
$WebView2BootstrapperUrl = 'https://go.microsoft.com/fwlink/p/?LinkId=2124703'

function Invoke-Checked {
    param([Parameter(Mandatory)][string]$Command, [string[]]$Arguments)
    & $Command @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Command が失敗しました（終了コード $LASTEXITCODE）"
    }
}

function Get-MsiQueryValues {
    # MSI のデータベースを読み取り専用で開き、SQL の結果の 1 列目を返す。
    # WindowsInstaller.Installer は型情報を持たない COM なので、InvokeMember で呼ぶ。
    param([Parameter(Mandatory)][string]$Path, [Parameter(Mandatory)][string]$Query)
    $installer = New-Object -ComObject WindowsInstaller.Installer
    $database = $installer.GetType().InvokeMember('OpenDatabase', 'InvokeMethod', $null, $installer, @($Path, 0))
    $view = $database.GetType().InvokeMember('OpenView', 'InvokeMethod', $null, $database, @($Query))
    try {
        [void]$view.GetType().InvokeMember('Execute', 'InvokeMethod', $null, $view, $null)
        $values = [System.Collections.Generic.List[string]]::new()
        while ($true) {
            $record = $view.GetType().InvokeMember('Fetch', 'InvokeMethod', $null, $view, $null)
            if ($null -eq $record) { break }
            $values.Add($record.GetType().InvokeMember('StringData', 'GetProperty', $null, $record, @(1)))
        }
        return , $values.ToArray()
    } finally {
        [void]$view.GetType().InvokeMember('Close', 'InvokeMethod', $null, $view, $null)
        # ファイルを開いたままにすると、後の手順（バンドルの作成）で読めなくなることがあるので、すぐに離す。
        [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($view)
        [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($database)
        [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($installer)
    }
}

function Assert-MsiContents {
    # 言語ごとの MSI が、その言語で作られ、アンインストールの確認を持つことを確かめる。
    # .wxl のキーの抜けや、カスタムアクションの埋め込み忘れを、インストーラーを配る前に見つけるため。
    param([Parameter(Mandatory)][string]$Path, [Parameter(Mandatory)][int]$Language)
    $actual = Get-MsiQueryValues $Path "SELECT ``Value`` FROM ``Property`` WHERE ``Property`` = 'ProductLanguage'"
    if ($actual.Count -ne 1 -or $actual[0] -ne "$Language") {
        throw "$Path の ProductLanguage が $Language ではありません: $($actual -join ', ')"
    }
    $prompt = Get-MsiQueryValues $Path "SELECT ``Value`` FROM ``Property`` WHERE ``Property`` = 'VocrozSessionActivePrompt'"
    if ($prompt.Count -ne 1 -or [string]::IsNullOrWhiteSpace($prompt[0])) {
        throw "$Path にアンインストールの確認の本文（VocrozSessionActivePrompt）がありません"
    }
    $action = Get-MsiQueryValues $Path "SELECT ``Action`` FROM ``InstallExecuteSequence`` WHERE ``Action`` = 'VocrozConfirmUninstall'"
    if ($action.Count -ne 1) {
        throw "$Path の InstallExecuteSequence に VocrozConfirmUninstall がありません"
    }
    $shortcuts = Get-MsiQueryValues $Path 'SELECT `Name` FROM `Shortcut`'
    Write-Host "$Path : ProductLanguage=$Language, Shortcut=$($shortcuts -join ' / ')"
}

function Get-ProjectVersion {
    # バージョンの正本はルートの CMakeLists.txt の project()。ビルド済みのキャッシュから読む。
    $cache = Get-Content (Join-Path $BuildDir 'CMakeCache.txt')
    $line = $cache | Where-Object { $_ -match '^CMAKE_PROJECT_VERSION:STATIC=(.+)$' } | Select-Object -First 1
    if (-not $line) {
        throw "$BuildDir/CMakeCache.txt からバージョンを読めません。先に CMake で構成してください。"
    }
    return ($line -replace '^CMAKE_PROJECT_VERSION:STATIC=', '')
}

# MSI を作る言語。Culture は .wxl の Culture、Language は MSI の言語の LCID、Codepage は MSI の
# テーブルのコードページ（日本語のショートカット名を入れるため、日本語は 932）。
# バンドル（Bundle.wxs）は vocroz.<culture>.msi の名前で参照し、表示言語で片方だけを入れる。
$MsiCultures = @(
    @{ Culture = 'ja-JP'; Language = 1041; Codepage = 932 },
    @{ Culture = 'en-US'; Language = 1033; Codepage = 1252 }
)

$version = Get-ProjectVersion
$out = New-Item -ItemType Directory -Force -Path $OutDir
$stage = Join-Path $out 'stage'
$actions = Join-Path $out 'actions'
$redist = Join-Path $out 'redist'
Remove-Item -Recurse -Force $stage, $actions -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $redist | Out-Null

# 1. CMake の install でレイアウトを作る（起動スタブはルート、それ以外は app\）。
#    MSI に埋め込むカスタムアクションの DLL は利用者の PC に置かないので、既定の install には入れず、
#    コンポーネントを指定して別のフォルダに取り出す。
Invoke-Checked cmake @('--install', $BuildDir, '--config', $Config, '--prefix', $stage)
Invoke-Checked cmake @('--install', $BuildDir, '--config', $Config, '--component', 'uninstall_actions', '--prefix', $actions)

# 2. 自分たちの実行ファイルとカスタムアクションの DLL に署名する（証明書がなければスキップ）。
$ownExecutables = @(Join-Path $stage 'vocroz.exe') + (Get-ChildItem (Join-Path $stage 'app') -Filter '*.exe').FullName
$ownExecutables += Join-Path $actions 'vocroz-uninstall-actions.dll'
Invoke-VocrozSign -Path $ownExecutables

# 3. 更新パッケージ。署名した後の app\ をそのまま ZIP にする。
$package = Join-Path $out "vocroz-app-$version.zip"
Remove-Item -Force $package -ErrorAction SilentlyContinue
Compress-Archive -Path (Join-Path $stage 'app\*') -DestinationPath $package
$hash = (Get-FileHash -Algorithm SHA256 $package).Hash.ToLowerInvariant()
Set-Content -NoNewline -Path "$package.sha256" -Value $hash

# 4. WebView2 の Bootstrapper を取得する。
$bootstrapper = Join-Path $redist 'MicrosoftEdgeWebview2Setup.exe'
if (-not (Test-Path $bootstrapper)) {
    Invoke-WebRequest -Uri $WebView2BootstrapperUrl -OutFile $bootstrapper
}

# 5. 言語ごとに MSI を作って署名する。
# wix の標準出力がパイプラインに混ざらないよう、作った MSI のパスはリストに集める。
$msis = [System.Collections.Generic.List[string]]::new()
foreach ($entry in $MsiCultures) {
    $culture = $entry.Culture
    $msi = Join-Path $out "vocroz.$($culture.ToLowerInvariant()).msi"
    Invoke-Checked wix @(
        'build', (Join-Path $PSScriptRoot 'Package.wxs'),
        '-arch', 'x64',
        '-ext', 'WixToolset.Util.wixext',
        '-culture', $culture,
        '-loc', (Join-Path $PSScriptRoot "Package.$($culture.ToLowerInvariant()).wxl"),
        '-d', "VocrozVersion=$version",
        '-d', "ProductLanguage=$($entry.Language)",
        '-d', "ProductCodepage=$($entry.Codepage)",
        '-bindpath', "root=$stage",
        '-bindpath', "app=$(Join-Path $stage 'app')",
        '-bindpath', "actions=$actions",
        '-o', $msi)
    $msis.Add($msi)
}
Invoke-VocrozSign -Path $msis.ToArray()
for ($i = 0; $i -lt $MsiCultures.Count; ++$i) {
    Assert-MsiContents -Path $msis[$i] -Language $MsiCultures[$i].Language
}

# 6. バンドルを作る。署名するときは、Burn エンジンを取り出して署名してから戻し、
#    バンドル全体にも署名する（エンジンの署名がないと、実行時に昇格やキャッシュで失敗するため）。
$bundle = Join-Path $out "VOCROZ-Setup-$version.exe"
Invoke-Checked wix @(
    'build', (Join-Path $PSScriptRoot 'Bundle.wxs'),
    '-arch', 'x64',
    '-ext', 'WixToolset.BootstrapperApplications.wixext',
    '-ext', 'WixToolset.Util.wixext',
    '-d', "VocrozVersion=$version",
    '-bindpath', "msi=$out",
    '-bindpath', "redist=$redist",
    '-o', $bundle)
if (Test-VocrozSigningEnabled) {
    $engine = Join-Path $out 'engine.exe'
    Invoke-Checked wix @('burn', 'detach', $bundle, '-engine', $engine)
    Invoke-VocrozSign -Path @($engine)
    Invoke-Checked wix @('burn', 'reattach', $bundle, '-engine', $engine, '-o', $bundle)
    Invoke-VocrozSign -Path @($bundle)
    Remove-Item -Force $engine
}

Write-Host "MSI: $($msis -join ', ')"
Write-Host "インストーラー: $bundle"
Write-Host "更新パッケージ: $package (sha256 $hash)"
