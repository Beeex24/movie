<#
.SYNOPSIS
  Builds Destiny for distribution and packages it (folder, zip, installer).

.DESCRIPTION
  The same steps as .github/workflows/windows.yml, for a local Windows PC.
  Works from a plain terminal (VS Code, PowerShell): the Visual Studio C++
  environment (cl, ninja) is loaded automatically when it is missing.

  Needs: Visual Studio 2022 or its Build Tools ("Desktop development with C++"),
  Qt 6.8 MSVC 2022 64-bit, the LGPL shared FFmpeg build, and for the installer
  Inno Setup 6. Set QT_ROOT and FFMPEG_ROOT (environment variables), or pass
  -QtRoot / -FfmpegRoot.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\package.ps1
  powershell -ExecutionPolicy Bypass -File scripts\package.ps1 -SkipTests -SkipInstaller
#>
param(
    [string]$QtRoot = $env:QT_ROOT,
    [string]$FfmpegRoot = $env:FFMPEG_ROOT,
    [switch]$SkipTests,
    [switch]$SkipInstaller,
    [switch]$SkipZip
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$preset = 'windows-msvc-release'
$buildDir = Join-Path $root "build\$preset"
$dist = Join-Path $root 'dist\Destiny'

function Step($text) { Write-Host "`n=== $text ===" -ForegroundColor Cyan }
function Fail($text) { Write-Host "エラー: $text" -ForegroundColor Red; exit 1 }
function Run($exe, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) { Fail "$exe $($arguments -join ' ') が失敗しました（終了コード $LASTEXITCODE）" }
}

# --- Checks -------------------------------------------------------------------------------
Step '確認'
if (-not $QtRoot -or -not (Test-Path (Join-Path $QtRoot 'bin\windeployqt.exe'))) {
    Fail "Qt が見つかりません。環境変数 QT_ROOT に Qt の MSVC フォルダ（例: C:\Qt\6.8.3\msvc2022_64）を設定してください。現在: '$QtRoot'"
}
if (-not $FfmpegRoot -or -not (Test-Path (Join-Path $FfmpegRoot 'bin'))) {
    Fail "FFmpeg が見つかりません。環境変数 FFMPEG_ROOT に LGPL 版 FFmpeg を展開したフォルダ（bin\ include\ lib\ がある所）を設定してください。現在: '$FfmpegRoot'"
}
if ((Split-Path -Leaf $FfmpegRoot) -match 'gpl' -and (Split-Path -Leaf $FfmpegRoot) -notmatch 'lgpl') {
    Fail 'GPL 版の FFmpeg は配布に使えません。名前に lgpl が付いたビルドを使ってください。'
}
$env:QT_ROOT = $QtRoot
$env:FFMPEG_ROOT = $FfmpegRoot
Write-Host "Qt:     $QtRoot"
Write-Host "FFmpeg: $FfmpegRoot"

# --- Visual Studio C++ environment (cl, ninja) --------------------------------------------
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Step 'Visual Studio の C++ 環境を読み込み'
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { Fail 'Visual Studio 2022（または Build Tools）が見つかりません。' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { Fail 'Visual Studio に「C++ によるデスクトップ開発」が入っていません。' }
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    # Run vcvars64.bat in cmd and copy the resulting environment into this session.
    cmd /c "`"$vcvars`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { Fail 'cl.exe を読み込めませんでした。' }
}
if (-not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) {
    Fail 'ninja が見つかりません。Visual Studio Installer で「Windows 用 C++ CMake ツール」を追加してください。'
}

# --- Build, test, install -----------------------------------------------------------------
Step 'ビルド（配布用: LGPL 以外の FFmpeg では起動しない設定）'
Run cmake @('--preset', $preset, '-DDESTINY_DISTRIBUTION=ON')
Run cmake @('--build', '--preset', $preset)

if (-not $SkipTests) {
    Step 'テスト'
    $env:PATH = "$QtRoot\bin;$FfmpegRoot\bin;$env:PATH"
    Run ctest @('--test-dir', $buildDir, '--output-on-failure')
}

Step '配布用フォルダ（dist\Destiny）'
if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
Run cmake @('--install', $buildDir, '--prefix', $dist)

# License texts referred to by Qt (LGPL-3.0, which refers to GPL-3.0) and FFmpeg (LGPL-2.1).
$licenses = Join-Path $dist 'licenses'
New-Item -ItemType Directory -Force $licenses | Out-Null
foreach ($name in 'lgpl-3.0', 'gpl-3.0', 'lgpl-2.1') {
    $file = Join-Path $licenses "$name.txt"
    try {
        Invoke-WebRequest "https://www.gnu.org/licenses/$name.txt" -OutFile $file -UseBasicParsing
    } catch {
        Write-Host "警告: $name.txt を取得できませんでした。配布前に licenses\ に置いてください。" -ForegroundColor Yellow
    }
}

# The Visual C++ runtime: copy its DLLs next to Destiny.exe when Visual Studio provides them,
# so the app starts on a PC without the runtime installed.
if ($env:VCToolsRedistDir) {
    $crt = Get-ChildItem (Join-Path $env:VCToolsRedistDir 'x64') -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($crt) { Copy-Item (Join-Path $crt.FullName '*.dll') $dist -Force }
}

Step '起動確認（スモークテスト）'
$p = Start-Process (Join-Path $dist 'Destiny.exe') -ArgumentList '--smoke-test' -PassThru -Wait
if ($p.ExitCode -ne 0) { Fail "パッケージした Destiny.exe の起動確認に失敗しました（終了コード $($p.ExitCode)）" }

$version = (Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value

if (-not $SkipZip) {
    Step 'zip'
    $zip = Join-Path $root "dist\Destiny-$version-windows-x64.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path $dist -DestinationPath $zip
    Write-Host $zip
}

if (-not $SkipInstaller) {
    Step 'インストーラ（Inno Setup）'
    $iscc = Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'
    if (-not (Test-Path $iscc)) {
        Write-Host 'Inno Setup 6 が見つからないため、インストーラは作りません（https://jrsoftware.org/isinfo.php）。' -ForegroundColor Yellow
    } else {
        Run $iscc @("/DAppVersion=$version", (Join-Path $root 'installer\Destiny.iss'))
        Write-Host (Join-Path $root "dist\installer\Destiny-$version-setup-x64.exe")
    }
}

Step "完了（Destiny $version）"
